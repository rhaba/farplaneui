#include "chatinput.hpp"
#include "checker.hpp"
#include <cstdio>
#include <cstdlib>

using namespace farplaneui::chatinput;
using namespace farplaneui::checker;
static void Check(bool ok, const char* label)
{
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", label); std::exit(1); }
}

static Key Press(unsigned vk) { return {vk, false, false, false, false, false}; }
static Key Ctrl(unsigned vk) { Key k = Press(vk); k.ctrl = true; return k; }
static Key Shift(unsigned vk) { Key k = Press(vk); k.shift = true; return k; }
static Key Held(Key k) { k.repeat = true; return k; }
static Key Released(Key k) { k.up = true; k.repeat = true; return k; }
static Key WithAlt(Key k) { k.alt = true; return k; }
static Gate Keys(bool space, bool slash) { Gate g; g.space = space; g.slash = slash; return g; }

int main()
{
    Check(TellSender("Alice>> hello") == "Alice", "incoming tell");
    Check(TellSender("[12:34] Bob>> hello") == "Bob", "timestamp");
    Check(TellSender("Alice-World>> hello") == "Alice-World", "world suffix");
    Check(TellSender("hello").empty(), "not a tell");
    Check(TellSender(">> hello").empty(), "empty sender");
    Check(TellSender("/command>> hello").empty(), "reject command characters");
    Check(ReplyCommand(TellSender("Alice>> hello")) == "/tell Alice ", "reply recipient");
    Check(ReplyCommand("") == "/tell ", "no previous tell");
    Check(Opening('R', true, false, true, true) == Open::Reply, "Ctrl R reply");
    Check(Opening('R', false, false, true, true) == Open::None, "plain R stays game key");
    Check(Opening('R', true, true, true, true) == Open::None, "Alt modifier stays game key");
    Check(Opening('1', true, false, true, true) == Open::None, "macro shortcut");
    Check(Opening(0x20, false, false, true, true) == Open::Empty, "Space opens custom input");
    Check(Opening(0xBF, false, false, true, true) == Open::Slash, "slash prefix");
    Check(Opening(0x6F, false, false, true, true) == Open::Slash, "keypad slash");
    Check(Opening(0x20, false, false, false, false) == Open::None, "disabled opening key");
    Check(Opening(0x0D, false, false, true, true) == Open::None, "Enter confirms menus");
    Check(Opening('S', true, false, true, true) == Open::Say, "Ctrl S say");
    Check(Opening('T', true, false, true, true) == Open::Tell, "Ctrl T tell");
    Check(Opening('P', true, false, true, true) == Open::Party, "Ctrl P party");
    Check(Opening('L', true, false, true, true) == Open::Linkshell, "Ctrl L linkshell");
    Check(Opening('S', true, true, true, true) == Open::None, "Alt S stays game key");
    Check(Opening('T', false, false, true, true) == Open::None, "plain T stays game key");
    Check(Opening('S', true, false, true, true, true) == Open::None, "Ctrl Shift S stays game key");
    Check(Opening('R', true, false, true, true, true) == Open::None, "Ctrl Shift R stays game key");
    Check(ApplyMode("/say hello", "/party ") == "/party hello", "say to party keeps the message");
    Check(ApplyMode("/tell Alice hello there", "/say ") == "/say hello there", "tell to say drops the recipient");
    Check(ApplyMode("/l hi there", "/say ") == "/say hi there", "short command keeps its text");
    Check(ApplyMode("draft", "/say ") == "/say draft", "plain draft is the message");
    Check(ApplyMode("", "/tell ") == "/tell ", "empty tell");
    Check(ApplyMode("/", "/linkshell ") == "/linkshell ", "slash becomes the command");
    Check(ApplyMode("/p", "/say ") == "/say ", "bare command");
    Check(ApplyMode("/T Alice hello", "/party ") == "/party hello", "tell alias to party");
    Check(ApplyMode("/say hello", "/tell ") == "/tell hello", "say to tell keeps the message");
    ReplyHistory replies;
    Check(replies.Next().empty(), "empty reply history");
    Check(ReplyHistory::Retarget("", "") == "/tell ", "open reply without history");
    Check(ReplyHistory::Retarget("/tell Alice hello", "") == "/tell Alice hello", "no history preserves manually addressed draft");
    Check(ReplyHistory::Retarget("/tell ", "") == "/tell ", "repeat without history is stable");
    replies.Observe("Alice");
    Check(replies.Next() == "Alice" && replies.Next() == "Alice", "single sender wraps");
    replies.Observe("Bob");
    replies.Observe("Carol");
    replies.ResetCycle();
    Check(replies.Next() == "Carol", "new reply starts with newest sender");
    Check(replies.Next() == "Bob" && replies.Next() == "Alice" && replies.Next() == "Carol", "cycle older senders and wrap");
    replies.Observe("BOB");
    replies.Observe("BOB"); // Ashita and publish paths may observe the same tell.
    replies.ResetCycle();
    Check(replies.Next() == "BOB" && replies.Next() == "Carol" && replies.Next() == "Alice" && replies.Next() == "BOB", "unique case-insensitive MRU senders");
    replies.Observe("Dave");
    Check(replies.Next() == "Carol", "incoming tell does not reset selected recipient");
    replies.ResetCycle();
    Check(replies.Next() == "Dave", "next input session restarts at newest");
    Check(ReplyHistory::Retarget("/tell Alice hello there", "Bob") == "/tell Bob hello there", "preserve message while cycling");
    Check(ReplyHistory::Retarget("/T Alice hello", "Bob") == "/tell Bob hello", "tell alias");
    Check(ReplyHistory::Retarget("/tell Alice", "Bob") == "/tell Bob ", "recipient without body");
    Check(ReplyHistory::Retarget("/tell ", "Bob") == "/tell Bob ", "empty recipient");
    Check(ReplyHistory::Retarget("draft message", "Bob") == "/tell Bob draft message", "keep plain draft");
    Check(ReplyHistory::Retarget("/tell Alice {Hello!}  world", "Bob") == "/tell Bob {Hello!}  world", "preserve phrase and whitespace");
    Check(ReplyHistory::Retarget("/", "Bob") == "/tell Bob ", "slash-opened field becomes the reply");
    Check(ReplyHistory::Retarget("/l hi there", "Bob") == "/tell Bob hi there", "other command: its text moves into the tell");
    Check(ReplyHistory::Retarget("/p", "Bob") == "/tell Bob ", "bare other command");
    Check(ReplyHistory::Retarget("/tell", "Bob") == "/tell Bob ", "bare /tell");
    ReplyHistory peek;
    peek.Observe("Alice");
    peek.Observe("Bob");
    Check(peek.Peek() == "Bob" && peek.Peek() == "Bob", "peek does not move the cycle");
    peek.Select(peek.Peek());
    Check(peek.Peek() == "Alice", "select commits the peeked sender");
    ReplyHistory bounded;
    for (int i = 0; i < 25; ++i) bounded.Observe("Sender" + std::to_string(i));
    for (int i = 24; i >= 5; --i) Check(bounded.Next() == "Sender" + std::to_string(i), "bounded history order");
    Check(bounded.Next() == "Sender24", "oldest senders evicted");
    const auto easy = Format(12, 0x42, 0xAE, "Crab");
    Check(easy.find("Crab") != std::string::npos && easy.find("like easy prey") != std::string::npos && easy.find("12") != std::string::npos, "easy prey check");
    Check(easy.find("High Defense") == std::string::npos, "even defense adds no note");
    const auto tough = Format(40, 0x45, 0xAD, "Goblin");
    Check(tough.find("tough") != std::string::npos && tough.find("High Defense") != std::string::npos, "tough with high defense");
    Check(Format(12, 0x01, 0x01, "Crab").empty(), "other message basic is not a check");
    Check(Format(12, 0x42, 0xAE, "").empty(), "check needs a name");
    const auto gauge = Format(0, 0x40, 0xF9, "King");
    Check(gauge.find("???") != std::string::npos && gauge.find("Impossible to gauge!") != std::string::npos, "impossible to gauge");
    const auto known = Format(80, 0x40, 0xF9, "King");
    Check(known.find("80") != std::string::npos && known.find("???") == std::string::npos, "widescan level replaces the question marks");
    Check(ResolvedLevel(-1, true, 55) == 55 && ResolvedLevel(12, true, 55) == 12 && ResolvedLevel(0, false, 55) == 0, "packet level wins unless it is missing");
    // The closed line's gate.
    constexpr unsigned kSpace = 0x20, kSlash = 0xBF;
    const Gate on = Keys(true, true);
    Gate addon = on, gameBar = on, field = on, menu = on;
    menu.gameMenu = true;
    addon.addonOwns = true;
    gameBar.gameBarOpen = true;
    field.textField = true;
    const auto say = OnClosed(Ctrl('S'), on);
    Check(say.open == Open::Say && say.block, "Ctrl S opens say, hidden from the game");
    const auto other = OnClosed(Ctrl('S'), addon);
    Check(other.open == Open::None && !other.block, "another addon's key passes");
    Check(!OnClosed(Ctrl('S'), gameBar).block, "game input bar already open: the key is the game's");
    Check(!OnClosed(Ctrl('S'), field).block, "another text field is typing: the key is its");
    Check(!OnClosed(Press(kSpace), menu).block && OnClosed(Press(kSpace), menu).open == Open::None, "a game menu is up: Space is the menu's");
    Check(!OnClosed(Press(kSlash), menu).block && OnClosed(Press(kSlash), menu).open == Open::None, "a game menu is up: / is the menu's");
    const auto overMenu = OnClosed(Ctrl('R'), menu);
    Check(overMenu.open == Open::Reply && overMenu.block, "Ctrl R replies with a game menu (the macro bar) up");
    Gate menuField = menu;
    menuField.gameBarOpen = true;
    Check(!OnClosed(Ctrl('R'), menuField).block, "a menu's own text field keeps Ctrl R");
    Check(!OnClosed(Press('S'), on).block, "plain S is the game's");
    Check(!OnClosed(Press(kVkEnter), on).block, "Enter never opens the line");
    const auto held = OnClosed(Held(Ctrl('S')), on);
    Check(held.open == Open::None && held.block, "held mode key does not reopen, stays hidden");
    const auto up = OnClosed(Released(Ctrl('S')), on);
    Check(up.open == Open::None && up.block, "opening key's release stays hidden");
    Check(OnClosed(Press(kSpace), on).open == Open::Empty, "Space opens an empty line");
    Check(OnClosed(Press(kSlash), on).open == Open::Slash, "slash opens with a slash");
    Check(!OnClosed(Press(kSpace), Keys(false, false)).block, "Space off: Space is the game's");
    Check(OpenText(Open::Slash) == "/" && OpenText(Open::Empty).empty() && OpenText(Open::Reply).empty() &&
              OpenText(Open::Party) == "/party ", "each opening's starting text");
    const auto k = KeyOf('S', 0xC0000001u, true, false, false);
    Check(k.up && k.repeat && k.ctrl && k.vk == 'S', "key-up lParam bits");
    const auto first = KeyOf('S', 0x00000001u, false, false, false);
    Check(!first.up && !first.repeat, "first press lParam bits");
    // The open line.
    Check(OnOpen(Ctrl('P'), true).mode == Open::Party, "Ctrl P switches to party");
    const auto heldMode = OnOpen(Held(Ctrl('P')), true);
    Check(heldMode.mode == Open::None && heldMode.block, "held mode key steps once, stays hidden");
    Check(OnOpen(Ctrl('P'), false).mode == Open::None, "unfocused line does not switch modes");
    Check(OnOpen(Ctrl('V'), true).paste, "Ctrl V pastes");
    Check(OnOpen(Shift(kVkInsert), true).paste, "Shift Insert pastes");
    Check(!OnOpen(WithAlt(Ctrl('V')), true).paste, "Ctrl Alt V does not paste");
    Check(!OnOpen(Ctrl('V'), false).paste, "unfocused line does not paste");
    Check(OnOpen(Press(kVkEscape), true).cancel, "Escape closes a focused line");
    Check(OnOpen(Press(kVkEscape), false).cancel, "Escape closes an unfocused line too");
    Check(!OnOpen(Released(Press(kVkEscape)), true).cancel, "Escape's release does not close");
    Check(OnOpen(Press(kVkEnter), true).send, "Enter sends");
    Check(OnOpen(Press(kVkEnter), false).send, "Enter sends an unfocused line too");
    Check(OnOpen(Press('A'), true).block, "typing is hidden from the game");
    Check(!OnOpen(Press('A'), false).block, "unfocused line: keys reach the game");
    Check(!OnOpen(Press(kVkEscape), false).block, "unfocused line: Escape still reaches the game");
    std::puts("chat input tests passed");
}
