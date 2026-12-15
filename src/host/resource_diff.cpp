/**
 * Resource comparison (comparison builds): read the game's data files through Tsunagi's own
 * readers and compare with what Ashita's resource manager reports, then log the result to the
 * host comparison log. Ashita's answers are what FarplaneUI uses; nothing here changes behaviour.
 *
 * Runs once per session, starting a few seconds after the first call, a slice per frame so no
 * single frame does all the work: file paths, string tables, spell records, ability records,
 * every item, a sample of item lookups by name, status icons and monster ability names. Each area logs its first few differences in
 * detail and one summary line.
 */
#include "host.hpp"

#if FARPLANEUI_HOST_DIFF

#include "resources/action_table.hpp" // Tsunagi
#include "resources/dialog_table.hpp" // Tsunagi
#include "resources/file_table.hpp"   // Tsunagi
#include "resources/item_table.hpp"   // Tsunagi
#include "resources/status_icon_table.hpp" // Tsunagi
#include "resources/string_table.hpp" // Tsunagi

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace host
{
    namespace
    {
        constexpr unsigned kStartAfterFrames = 300; // about ten seconds in, clear of the login rush
        constexpr unsigned kItemsPerFrame    = 150;
        constexpr unsigned kDetailLines      = 8;   // differences logged in full, per area
        constexpr std::uint32_t kActionFile  = 81;
        constexpr std::uint32_t kItemFiles[] = {73, 74, 75, 76, 77, 91, 55667, 55668, 55669, 55670, 55671, 55675};

        struct NamedTable
        {
            const char* name;
            std::uint32_t fileId;
        };
        // Ashita's table names and the file each is read from.
        constexpr NamedTable kTables[] = {{"buffs.names", 55732}, {"jobs.names", 55467}, {"zones.names", 55465}, {"spells.names", 55702}, {"abilities.names", 55701}};

        // File ids whose paths are compared: the ones the readers and FarplaneUI ask for, then a spread of all ids.
        constexpr std::uint32_t kPathIds[] = {12,    73,    74,    75,    76,    77,    81,    87,    91,    7027,  7035,  55465, 55467, 55545,
                                              55665, 55667, 55668, 55669, 55670, 55671, 55675, 55701, 55702, 55732, 55733, 55734};

        struct Tally
        {
            unsigned long long checks{0};
            unsigned differing{0};
            unsigned placeholders{0}; // "#number" in the file, empty from Ashita
            unsigned detailed{0};
        };

        enum class Stage
        {
            Waiting,
            Paths,
            Strings,
            Spells,
            Abilities,
            Items,
            Names,
            Status,
            Dialog,
            Done,
        };

        struct State
        {
            Stage stage{Stage::Waiting};
            unsigned frame{0};
            std::string logPath;
            std::optional<tsunagi::resources::FileTable> files;
            std::optional<tsunagi::resources::ActionTable> actions;
            std::optional<tsunagi::resources::ItemTable> items;
            std::optional<tsunagi::resources::StringTable> spellNames;
            std::optional<tsunagi::resources::StringTable> abilityNames;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges; // item id ranges still to walk
            std::size_t range{0};
            std::uint32_t next{0};
            Tally tally;
            // How Ashita's item icon relates to the file's: counts per form.
            unsigned iconAsStored{0}, iconOther{0}, iconNone{0};
            unsigned itemsBoth{0}, itemsOnlyAshita{0}, itemsOnlyOurs{0}, itemsOnlyOursNamed{0};
        };
        State g_res;

        void Note(const std::string& text)
        {
            FILE* f = nullptr;
            if (g_res.logPath.empty() || ::fopen_s(&f, g_res.logPath.c_str(), "a") != 0 || f == nullptr)
                return;
            std::fputs(("resources: " + text + "\n").c_str(), f);
            std::fclose(f);
        }

        auto Hex(const void* data, const std::size_t size) -> std::string
        {
            static const char digits[] = "0123456789abcdef";
            std::string out;
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            for (std::size_t i = 0; i < size; ++i)
            {
                out += digits[bytes[i] >> 4];
                out += digits[bytes[i] & 0xF];
            }
            return out;
        }

        // Text for the log: line breaks and other control bytes shown as \xNN, cut to a sane length.
        auto Shown(const std::string_view text) -> std::string
        {
            std::string out = "\"";
            for (std::size_t i = 0; i < text.size() && i < 80; ++i)
            {
                const auto c = static_cast<unsigned char>(text[i]);
                if (c < 0x20 || c >= 0x7F)
                {
                    char buf[8];
                    ::sprintf_s(buf, "\\x%02X", c);
                    out += buf;
                }
                else
                    out += static_cast<char>(c);
            }
            return out + (text.size() > 80 ? "\"..." : "\"");
        }

        auto View(const char* text) -> std::string_view { return text != nullptr ? std::string_view(text) : std::string_view(); }

        // One comparison. `what` names the thing compared; the two sides are already text.
        void Check(const std::string& what, const std::string& ashita, const std::string& ours)
        {
            ++g_res.tally.checks;
            // The files mark an unused entry with a lone "."; Ashita reports those as empty or as "(Empty)".
            if (ashita == ours || (ours == "\".\"" && (ashita == "\"\"" || ashita == "\"(Empty)\"")))
                return;
            // A name the file gives as "#" and a number is another kind of unused entry; Ashita reports it empty.
            if (ours.size() > 2 && ours[1] == '#' && ashita == "\"\"")
            {
                ++g_res.tally.placeholders;
                return;
            }
            ++g_res.tally.differing;
            if (g_res.tally.detailed++ < kDetailLines)
                Note("  differs: " + what + "  ashita " + ashita + "  tsunagi " + ours);
        }

        void Finish(const char* area, const std::string& extra = {})
        {
            Note(std::string("summary: ") + area + " " + std::to_string(g_res.tally.checks) + " checks, " + std::to_string(g_res.tally.differing) + " differing" +
                 (g_res.tally.placeholders != 0 ? ", " + std::to_string(g_res.tally.placeholders) + " \"#number\" placeholders Ashita reports empty" : "") +
                 (extra.empty() ? "" : "; " + extra));
            g_res.tally = Tally{};
        }

        auto LoadStrings(const std::uint32_t fileId) -> std::optional<tsunagi::resources::StringTable>
        {
            if (const auto path = g_res.files->EffectivePath(fileId))
                if (auto table = tsunagi::resources::StringTable::Load(*path))
                    return std::move(*table);
            return std::nullopt;
        }

        auto OurText(const std::optional<tsunagi::resources::StringTable>& table, const std::uint32_t index) -> std::string
        {
            if (table)
                if (const auto text = table->Text(index))
                    return std::string(*text);
            return {};
        }

        // The overlay folders of the file redirector this client runs with (XiPivot), in priority
        // order, from its settings file: [settings] root_path and the numbered keys of [overlays].
        auto PivotOverlays(const std::string& ashitaDir) -> std::vector<std::filesystem::path>
        {
            FILE* f = nullptr;
            if (::fopen_s(&f, (ashitaDir + "\\config\\pivot\\pivot.ini").c_str(), "r") != 0 || f == nullptr)
                return {};
            std::string root, section;
            std::vector<std::pair<int, std::string>> numbered;
            char line[1024];
            while (std::fgets(line, sizeof(line), f) != nullptr)
            {
                std::string text = line;
                while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
                    text.pop_back();
                if (text.empty() || text[0] == ';' || text[0] == '#')
                    continue;
                if (text[0] == '[')
                {
                    section = text;
                    continue;
                }
                const auto eq = text.find('=');
                if (eq == std::string::npos)
                    continue;
                const std::string key = text.substr(0, eq), value = text.substr(eq + 1);
                if (section == "[settings]" && key == "root_path")
                    root = value;
                else if (section == "[overlays]" && !value.empty())
                    numbered.emplace_back(std::atoi(key.c_str()), value);
            }
            std::fclose(f);
            std::sort(numbered.begin(), numbered.end());
            std::vector<std::filesystem::path> out;
            if (!root.empty())
                for (const auto& [index, name] : numbered)
                    out.push_back(std::filesystem::path(root) / name);
            return out;
        }

        // The game's folder is where its main module was loaded from; no host needed to know it.
        auto Prepare(Core* core) -> bool
        {
            g_res.logPath = std::string(core->GetInstallPath()) + "\\logs\\farplaneui_hostdiff.log";
            char module[MAX_PATH]{};
            const HMODULE game = ::GetModuleHandleA("FFXiMain.dll");
            if (game == nullptr || ::GetModuleFileNameA(game, module, MAX_PATH) == 0)
            {
                Note("comparison not started: the game module was not found");
                return false;
            }
            const auto install = std::filesystem::path(module).parent_path();
            auto files         = tsunagi::resources::FileTable::Load(install);
            if (!files)
            {
                Note("comparison not started: no file tables under " + install.string());
                return false;
            }
            g_res.files = std::move(*files);
            auto overlays = PivotOverlays(core->GetInstallPath());
            std::string overlayNames;
            for (const auto& o : overlays)
                overlayNames += (overlayNames.empty() ? "" : ", ") + o.filename().string();
            Note("file overlays: " + (overlays.empty() ? std::string("none") : overlayNames));
            g_res.files->SetOverlays(std::move(overlays));
            if (const auto path = g_res.files->EffectivePath(kActionFile))
                if (auto actions = tsunagi::resources::ActionTable::Load(*path))
                    g_res.actions = std::move(*actions);
            std::vector<std::filesystem::path> itemPaths;
            for (const std::uint32_t id : kItemFiles)
                if (const auto path = g_res.files->EffectivePath(id))
                    itemPaths.push_back(*path);
            g_res.items        = tsunagi::resources::ItemTable::Open(itemPaths);
            g_res.ranges       = g_res.items->Ranges();
            g_res.spellNames   = LoadStrings(55702);
            g_res.abilityNames = LoadStrings(55701);
            Note("comparison started: game folder " + install.string() + ", " + std::to_string(g_res.files->Count()) + " file ids, " +
                 std::to_string(g_res.actions ? g_res.actions->SpellCount() : 0) + " spells, " + std::to_string(g_res.actions ? g_res.actions->AbilityCount() : 0) +
                 " abilities, " + std::to_string(g_res.items->FileCount()) + " item files (" + std::to_string(g_res.items->SlotCount()) + " slots)");
            return true;
        }

        auto LowerSlashes(std::string path) -> std::string
        {
            for (char& c : path)
            {
                if (c == '/')
                    c = '\\';
                else if (c >= 'A' && c <= 'Z')
                    c = static_cast<char>(c - 'A' + 'a');
            }
            return path;
        }

        void ComparePaths(Resources* rm)
        {
            const auto one = [&](const std::uint32_t id) {
                char buffer[MAX_PATH]{};
                rm->GetFilePath(id, buffer, sizeof(buffer));
                const auto ours = g_res.files->Path(id);
                Check("path of file " + std::to_string(id), LowerSlashes(buffer), ours ? LowerSlashes(ours->string()) : std::string());
            };
            for (const std::uint32_t id : kPathIds)
                one(id);
            for (std::uint32_t id = 1; id < g_res.files->Count(); id += 211)
                one(id);
            Finish("file paths");
        }

        void CompareStrings(Resources* rm)
        {
            for (const NamedTable& t : kTables)
            {
                const auto table = LoadStrings(t.fileId);
                const std::uint32_t count = table ? table->Count() : 0;
                for (std::uint32_t i = 0; i < count; ++i)
                    Check(std::string(t.name) + "[" + std::to_string(i) + "]", Shown(View(rm->GetString(t.name, i))), Shown(OurText(table, i)));
                Finish(t.name, std::to_string(count) + " entries");
            }
        }

        void CompareSpells(Resources* rm)
        {
            const std::uint32_t count = g_res.actions ? g_res.actions->SpellCount() : 0;
            unsigned both = 0, onlyAshita = 0, onlyOurs = 0;
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const Spell* a = rm->GetSpellById(i);
                const auto* o  = g_res.actions ? g_res.actions->Spell(i) : nullptr;
                // A record that is all zero but its end marker is an empty slot; either side may leave it out.
                const bool ours = o != nullptr && (o->Index != 0 || i == 0);
                if (a == nullptr || !ours)
                {
                    onlyAshita += a != nullptr && !ours;
                    onlyOurs += a == nullptr && ours;
                    continue;
                }
                ++both;
                Check("spell " + std::to_string(i) + " record", Hex(a, sizeof(tsunagi::resources::SpellRecord)), Hex(o, sizeof(tsunagi::resources::SpellRecord)));
                Check("spell " + std::to_string(i) + " name", Shown(View(a->Name[0])), Shown(OurText(g_res.spellNames, i)));
            }
            Finish("spells", std::to_string(both) + " on both sides, " + std::to_string(onlyAshita) + " only Ashita, " + std::to_string(onlyOurs) + " only Tsunagi");
        }

        void CompareAbilities(Resources* rm, const Player* player)
        {
            const std::uint32_t count = g_res.actions ? g_res.actions->AbilityCount() : 0;
            unsigned both = 0, onlyAshita = 0, onlyOurs = 0;
            for (std::uint32_t i = 0; i < count; ++i)
            {
                const Ability* a = rm->GetAbilityById(i);
                const auto* o    = g_res.actions ? g_res.actions->Ability(i) : nullptr;
                const bool ours  = o != nullptr && (o->Id != 0 || i == 0);
                if (a == nullptr || !ours)
                {
                    onlyAshita += a != nullptr && !ours;
                    onlyOurs += a == nullptr && ours;
                    continue;
                }
                ++both;
                Check("ability " + std::to_string(i) + " record", Hex(a, sizeof(tsunagi::resources::AbilityRecord)), Hex(o, sizeof(tsunagi::resources::AbilityRecord)));
                Check("ability " + std::to_string(i) + " name", Shown(View(a->Name[0])), Shown(OurText(g_res.abilityNames, i)));
            }
            Finish("abilities", std::to_string(both) + " on both sides, " + std::to_string(onlyAshita) + " only Ashita, " + std::to_string(onlyOurs) + " only Tsunagi");

            // Ashita's lookup by recast timer does not return the first ability in the file: it seems
            // to return one the player has. Try that reading two ways (the "has ability" question
            // asked with the record's id, and with the id less the 0x200 where job abilities start).
            for (int form = 0; form < 3 && g_res.actions; ++form)
            {
                unsigned answered = 0;
                for (std::uint32_t timer = 0; timer < 1024; ++timer)
                {
                    const Ability* a = rm->GetAbilityByTimerId(timer);
                    answered += a != nullptr;
                    const tsunagi::resources::AbilityRecord* o = nullptr;
                    for (std::uint32_t id = 0; id < count && o == nullptr; ++id)
                    {
                        const auto* candidate = g_res.actions->Ability(id);
                        if (candidate->RecastTimerId != timer || (candidate->Id == 0 && id != 0))
                            continue;
                        if (form == 0 || (player != nullptr && (form == 1 || id >= 0x200) && player->HasAbility(form == 1 ? id : id - 0x200)))
                            o = candidate;
                    }
                    Check("ability for timer " + std::to_string(timer), a != nullptr ? std::to_string(a->Id) + " (type " + std::to_string(a->Type) + ")" : "none",
                          o != nullptr ? std::to_string(o->Id) + " (type " + std::to_string(o->Type) + ")" : "none");
                }
                static const char* const kForms[] = {"ability by timer, first in file", "ability by timer, first the player has (by id)",
                                                     "ability by timer, first the player has (by id - 0x200)"};
                Finish(kForms[form], "Ashita answered for " + std::to_string(answered) + " timers");
            }
        }

        void CompareItem(Resources* rm, const std::uint32_t id)
        {
            const Item* a = rm->GetItemById(id);
            const auto o  = g_res.items->Read(id);
            if (a == nullptr || !o)
            {
                g_res.itemsOnlyAshita += a != nullptr && !o;
                g_res.itemsOnlyOurs += a == nullptr && o.has_value();
                g_res.itemsOnlyOursNamed += a == nullptr && o.has_value() && !o->name.empty() && o->name != ".";
                if (a != nullptr && g_res.itemsOnlyAshita <= 3)
                    Note("  only Ashita has item " + std::to_string(id) + ": id field " + std::to_string(a->Id) + " name " + Shown(View(a->Name[0])));
                if (o && g_res.itemsOnlyOurs <= 3)
                    Note("  only Tsunagi has item " + std::to_string(id) + ": name " + Shown(o->name));
                return;
            }
            ++g_res.itemsBoth;
            const std::string item = "item " + std::to_string(id) + " ";
            const auto number      = [&](const char* field, const std::uint32_t theirs, const std::uint32_t ours) {
                Check(item + field, std::to_string(theirs), std::to_string(ours));
            };
            number("Id", a->Id, o->id);
            number("Flags", a->Flags, o->flags);
            number("StackSize", a->StackSize, o->stackSize);
            number("Type", a->Type, o->type);
            number("ResourceId", a->ResourceId, o->resourceId);
            number("Targets", a->Targets, o->targets);
            number("Article", a->Article, o->article);
            number("ImageType", a->ImageType, o->icon.type);
            Check(item + "Name", Shown(View(a->Name[0])), Shown(o->name));
            Check(item + "LogNameSingular", Shown(View(a->LogNameSingular[0])), Shown(o->logSingular));
            Check(item + "LogNamePlural", Shown(View(a->LogNamePlural[0])), Shown(o->logPlural));
            Check(item + "Description", Shown(View(a->Description[0])), Shown(o->description));
            std::string theirName(reinterpret_cast<const char*>(a->ImageName), sizeof(a->ImageName));
            if (const auto zero = theirName.find('\0'); zero != std::string::npos)
                theirName.resize(zero);
            Check(item + "ImageName", Shown(theirName), Shown(o->icon.name));

            // The icon. Ashita's ImageSize is the file's own size field, which also counts the 17 bytes
            // (type and name) that come before the bitmap; its Bitmap is the bitmap as stored.
            constexpr std::size_t kBeforeBitmap = 17;
            if (a->ImageSize == 0)
                ++g_res.iconNone;
            else if (a->ImageSize == o->icon.bitmap.size() + kBeforeBitmap && o->icon.bitmap.size() <= sizeof(a->Bitmap) &&
                     std::memcmp(a->Bitmap, o->icon.bitmap.data(), o->icon.bitmap.size()) == 0)
                ++g_res.iconAsStored;
            else if (g_res.iconOther++ < 3)
                Note("  icon of item " + std::to_string(id) + ": ashita size " + std::to_string(a->ImageSize) + " bytes " + Hex(a->Bitmap, 72) + "  stored size " +
                     std::to_string(o->icon.bitmap.size()) + " bytes " + Hex(o->icon.bitmap.data(), o->icon.bitmap.size() < 72 ? o->icon.bitmap.size() : 72));
        }

        // A slice of the item walk. Returns true when every range is done.
        auto CompareItems(Resources* rm) -> bool
        {
            for (unsigned done = 0; done < kItemsPerFrame; ++done)
            {
                while (g_res.range < g_res.ranges.size() && g_res.next >= g_res.ranges[g_res.range].second)
                {
                    ++g_res.range;
                    g_res.next = 0;
                }
                if (g_res.range >= g_res.ranges.size())
                {
                    Finish("items", std::to_string(g_res.itemsBoth) + " on both sides, " + std::to_string(g_res.itemsOnlyAshita) + " only Ashita, " +
                                        std::to_string(g_res.itemsOnlyOurs) + " only Tsunagi (" + std::to_string(g_res.itemsOnlyOursNamed) + " of them with a real name); icons: " + std::to_string(g_res.iconAsStored) + " same, " + std::to_string(g_res.iconOther) + " different, " +
                                        std::to_string(g_res.iconNone) + " none");
                    return true;
                }
                CompareItem(rm, g_res.ranges[g_res.range].first + g_res.next++);
            }
            return false;
        }

        void CompareNames(Resources* rm)
        {
            const auto idOf = [](const Item* item) { return item != nullptr ? std::to_string(item->Id) : std::string("none"); };
            const auto ours = [&](const std::string& name) {
                const auto found = g_res.items->FindByName(name);
                return found ? std::to_string(*found) : std::string("none");
            };
            unsigned sampled = 0;
            for (const auto& [first, count] : g_res.ranges)
                for (std::uint32_t i = 5; i < count && sampled < 400; i += 97)
                {
                    const auto item = g_res.items->Read(first + i);
                    if (!item || item->name.empty() || item->name == ".")
                        continue;
                    ++sampled;
                    Check("item named " + Shown(item->name) + " (language 0)", idOf(rm->GetItemByName(item->name.c_str(), 0)), ours(item->name));
                    Check("item named " + Shown(item->name) + " (language 2)", idOf(rm->GetItemByName(item->name.c_str(), 2)), ours(item->name));
                    if (sampled <= 40)
                    {
                        std::string upper = item->name;
                        for (char& c : upper)
                            if (c >= 'a' && c <= 'z')
                                c = static_cast<char>(c - 'a' + 'A');
                        Check("item named " + Shown(upper) + " (upper case)", idOf(rm->GetItemByName(upper.c_str(), 2)), ours(upper));
                    }
                }
            Check("item named \"no such item\"", idOf(rm->GetItemByName("no such item", 2)), ours("no such item"));
            Finish("item by name", std::to_string(sampled) + " names sampled");
        }
        void CompareStatusIcons(Resources* rm)
        {
            constexpr std::uint32_t kStatusIconFile = 87;
            const auto path  = g_res.files->EffectivePath(kStatusIconFile);
            auto table       = path ? tsunagi::resources::StatusIconTable::Load(*path) : std::unexpected(tsunagi::resources::StatusIconTableError::CannotOpen);
            if (!table)
            {
                Note("status icons: the file could not be read");
                return;
            }
            Note("status icons read from " + path->string());
            unsigned both = 0, onlyAshita = 0, iconSame = 0, iconDifferent = 0, headersShown = 0;
            for (std::uint32_t i = 0; i < table->Count(); ++i)
            {
                const IStatusIcon* a = rm->GetStatusIconByIndex(static_cast<std::uint16_t>(i));
                const auto* o        = table->Get(i);
                if (a == nullptr)
                    continue;
                ++both;
                const std::string icon   = "status " + std::to_string(i) + " ";
                const unsigned before    = g_res.tally.differing;
                const auto number        = [&](const char* field, const std::uint32_t theirs, const std::uint32_t ours) {
                    Check(icon + field, std::to_string(theirs), std::to_string(ours));
                };
                number("Index", a->Index, o->index);
                number("Id", a->Id, o->id);
                number("CanCancel", a->CanCancel, o->canCancel);
                number("HideTimer", a->HideTimer, o->hideTimer);
                number("ImageType", a->ImageType, o->icon.type);
                Check(icon + "Description", Shown(View(a->Description[0])), Shown(o->description));
                std::string theirName(reinterpret_cast<const char*>(a->ImageName), sizeof(a->ImageName));
                if (const auto zero = theirName.find('\0'); zero != std::string::npos)
                    theirName.resize(zero);
                Check(icon + "ImageName", Shown(theirName), Shown(o->icon.name));
                if (g_res.tally.differing != before && headersShown++ < 4)
                    Note("  status " + std::to_string(i) + " header as stored: " + Hex(o->header.data(), o->header.size()));
                const bool same = a->ImageSize == o->icon.bitmap.size() + tsunagi::resources::Icon::kBeforeBitmap - 4 && o->icon.bitmap.size() <= sizeof(a->Bitmap) &&
                                  std::memcmp(a->Bitmap, o->icon.bitmap.data(), o->icon.bitmap.size()) == 0;
                iconSame += same;
                if (!same && iconDifferent++ < 3)
                    Note("  icon of status " + std::to_string(i) + ": ashita size " + std::to_string(a->ImageSize) + " bytes " + Hex(a->Bitmap, 72) + "  stored size " +
                         std::to_string(o->icon.bitmap.size()) + " bytes " + Hex(o->icon.bitmap.data(), o->icon.bitmap.size() < 72 ? o->icon.bitmap.size() : 72));
            }
            for (std::uint32_t i = table->Count(); i < table->Count() + 4; ++i)
                onlyAshita += rm->GetStatusIconByIndex(static_cast<std::uint16_t>(i)) != nullptr;
            Finish("status icons", std::to_string(both) + " of " + std::to_string(table->Count()) + " on both sides, " + std::to_string(onlyAshita) +
                                       " past the end only Ashita; icons: " + std::to_string(iconSame) + " same, " + std::to_string(iconDifferent) + " different");
        }

        void CompareDialog(Resources* rm)
        {
            constexpr std::uint32_t kMonsterAbilities = 7035;
            const auto path  = g_res.files->EffectivePath(kMonsterAbilities);
            const auto table = path ? tsunagi::resources::DialogTable::Load(*path) : std::unexpected(tsunagi::resources::DialogTableError::CannotOpen);
            if (!table)
            {
                Note("monsters.abilities: the file could not be read");
                return;
            }
            for (std::uint32_t i = 0; i < table->Count(); ++i)
            {
                const auto text = table->Text(i);
                Check("monsters.abilities[" + std::to_string(i) + "]", Shown(View(rm->GetString("monsters.abilities", i))), Shown(text ? *text : std::string_view()));
            }
            Finish("monsters.abilities", std::to_string(table->Count()) + " entries");
        }
    } // namespace

    void CompareResources(Core* core)
    {
        if (core == nullptr || g_res.stage == Stage::Done)
            return;
        Resources* rm = core->GetResourceManager();
        if (rm == nullptr)
            return;
        try
        {
            switch (g_res.stage)
            {
                case Stage::Waiting:
                    if (++g_res.frame >= kStartAfterFrames)
                        g_res.stage = Prepare(core) ? Stage::Paths : Stage::Done;
                    break;
                case Stage::Paths:
                    ComparePaths(rm);
                    g_res.stage = Stage::Strings;
                    break;
                case Stage::Strings:
                    CompareStrings(rm);
                    g_res.stage = Stage::Spells;
                    break;
                case Stage::Spells:
                    CompareSpells(rm);
                    g_res.stage = Stage::Abilities;
                    break;
                case Stage::Abilities:
                    CompareAbilities(rm, core->GetMemoryManager() != nullptr ? core->GetMemoryManager()->GetPlayer() : nullptr);
                    g_res.stage = Stage::Items;
                    break;
                case Stage::Items:
                    if (CompareItems(rm))
                        g_res.stage = Stage::Names;
                    break;
                case Stage::Names:
                    CompareNames(rm);
                    g_res.stage = Stage::Status;
                    break;
                case Stage::Status:
                    CompareStatusIcons(rm);
                    g_res.stage = Stage::Dialog;
                    break;
                case Stage::Dialog:
                    CompareDialog(rm);
                    Note("comparison finished");
                    g_res.stage = Stage::Done;
                    break;
                default:
                    break;
            }
        }
        catch (...)
        {
            // Drop the area that faulted and carry on with the next one.
            Note("an area was stopped by a fault after " + std::to_string(g_res.tally.checks) + " checks; moving on");
            g_res.tally = Tally{};
            g_res.stage = g_res.stage == Stage::Waiting ? Stage::Done : static_cast<Stage>(static_cast<int>(g_res.stage) + 1);
        }
    }

    void CompareResourcesShutdown(void)
    {
        if (g_res.stage != Stage::Waiting && g_res.stage != Stage::Done)
            Note("comparison not finished: the plugin was unloaded first");
        g_res = State{};
    }
} // namespace host

#else

namespace host
{
    void CompareResources(Core*) {}
    void CompareResourcesShutdown(void) {}
} // namespace host

#endif
