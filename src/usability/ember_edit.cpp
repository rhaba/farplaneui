// usability/src/ember_edit.cpp — see ember_edit.h
#include "ember_edit.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace farplaneui::ember::usab::edit {
namespace st = farplaneui::ember::style;

// ============================================================================ Layout
void Layout::Register(const PanelSpec& s) {
    for (auto& e : specs_) if (e.id == s.id) { e = s; return; }
    specs_.push_back(s);
}
const PanelSpec* Layout::Spec(const std::string& id) const {
    for (auto& e : specs_) if (e.id == id) return &e;
    return nullptr;
}
Placement& Layout::Get(const std::string& id) {
    auto it = p_.find(id);
    if (it != p_.end()) return it->second;
    Placement p; if (const PanelSpec* s = Spec(id)) { p.r = s->def; p.dockIndex = s->dockIndex; }
    return p_[id] = p;
}
const Placement* Layout::Find(const std::string& id) const { auto it = p_.find(id); return it == p_.end() ? nullptr : &it->second; }
float Layout::PanelScale(const std::string& id) const { auto p = Find(id); return p ? p->scale : 1.f; }
ImVec2 Layout::PxMin(const std::string& id, float k) const {
    auto p = Find(id); const PanelSpec* s = Spec(id); RectL r = p ? p->r : (s ? s->def : RectL{});
    return ImVec2(std::floor(r.x * k), std::floor(r.y * k));
}
ImVec2 Layout::PxMax(const std::string& id, float k, float sizeMul) const {
    auto p = Find(id); const PanelSpec* s = Spec(id); RectL r = p ? p->r : (s ? s->def : RectL{});
    const float m = k * sizeMul * (p ? p->scale : 1.f); const ImVec2 a = PxMin(id, k);
    return ImVec2(std::floor(a.x + r.w * m), std::floor(a.y + r.h * m));
}
void Layout::Reset(const std::string& id) {
    const PanelSpec* s = Spec(id); if (!s) return;
    Placement& p = Get(id); p.r = s->def; p.scale = 1.f; p.dockIndex = s->dockIndex; dirty_ = true;
}
void Layout::ResetAll() { for (auto& s : specs_) Reset(s.id); }
void Layout::Save(const Setter& set) const {
    char b[32];
    for (auto& s : specs_) {
        const Placement* p = Find(s.id); if (!p) continue;
        const std::string k = "layout." + s.id + ".";
        std::snprintf(b, sizeof b, "%.0f", p->r.x); set((k + "x").c_str(), b);
        std::snprintf(b, sizeof b, "%.0f", p->r.y); set((k + "y").c_str(), b);
        std::snprintf(b, sizeof b, "%.0f", p->r.w); set((k + "w").c_str(), b);
        std::snprintf(b, sizeof b, "%.0f", p->r.h); set((k + "h").c_str(), b);
        std::snprintf(b, sizeof b, "%.2f", p->scale); set((k + "scale").c_str(), b);
        set((k + "collapsed").c_str(), p->collapsed ? "1" : "0");
        if (s.flags & kDockSlot) set((k + "dock").c_str(), std::to_string(p->dockIndex));
    }
}
void Layout::Load(const Getter& get) {
    for (auto& s : specs_) {
        Placement& p = Get(s.id); const std::string k = "layout." + s.id + ".";
        float v;
        auto f = [&](const char* n, float& out) { const char* t = get((k + n).c_str()); if (t && ParseFloat(t, v)) out = v; };
        f("x", p.r.x); f("y", p.r.y); f("w", p.r.w); f("h", p.r.h); f("scale", p.scale);
        p.r.w = Clamp(p.r.w, s.minW, s.maxW); p.r.h = Clamp(p.r.h, s.minH, s.maxH); p.scale = Clamp(p.scale, 0.75f, 1.5f);
        if (const char* t = get((k + "collapsed").c_str())) { bool c; if (ParseOnOff(t, c)) p.collapsed = c; }
        if (const char* t = get((k + "dock").c_str())) p.dockIndex = std::atoi(t);
    }
    dirty_ = false;
}

// ============================================================================ Editor: state
void Editor::SnapAll(Kv& out) const {
    out.clear(); L_.Save(KvSetter(out));
    if (rail_) rail_->SaveConfig([&out](const char* k, const std::string& v) { out[k] = v; });
}
void Editor::RestoreAll(const Kv& in) {
    L_.Load(KvGetter(in));
    if (rail_) rail_->LoadConfig(KvGetter(in));
}
void Editor::Begin() {
    if (on_) return;
    SnapAll(begin_); undo_.clear(); sel_.clear(); hover_.clear(); dragging_ = false; railDrag_.clear(); on_ = true;
    if (rail_) rail_->SetTabEdit(true);
}
void Editor::Done() {
    if (!on_) return;
    if (rail_) { rail_->CancelTabDrag(); rail_->SetTabEdit(false); }
    on_ = false; dragging_ = false; railDrag_.clear(); L_.dirty_ = true; if (onDone) onDone();
}
void Editor::Cancel() {
    if (!on_) return;
    if (rail_) { rail_->CancelTabDrag(); rail_->SetTabEdit(false); }
    RestoreAll(begin_); on_ = false; dragging_ = false; railDrag_.clear(); L_.dirty_ = true;
}
bool Editor::OnEsc() {
    if (!on_) return false;
    if (dragging_) { L_.Get(sel_).r = startRect_; dragging_ = false; guides_.clear(); return true; }
    if (!railDrag_.empty()) { railDrag_.clear(); return true; }
    if (rail_ && rail_->TabDragging()) { rail_->CancelTabDrag(); return true; }
    Done(); return true;
}
void Editor::PushUndo() {
    Kv k; SnapAll(k); undo_.push_back(std::move(k));
    while ((int)undo_.size() > settings.undoDepth) undo_.pop_front();
}
void Editor::Undo() { if (undo_.empty()) return; RestoreAll(undo_.back()); undo_.pop_back(); L_.dirty_ = true; }

// ============================================================================ Editor: input
Editor::Hit Editor::HitTest(const RectL& r, ImVec2 m, float t) const {
    const bool in = m.x >= r.x - t && m.x <= r.x + r.w + t && m.y >= r.y - t && m.y <= r.y + r.h + t;
    if (!in) return Hit::None;
    const bool l = std::fabs(m.x - r.x) <= t, rr = std::fabs(m.x - (r.x + r.w)) <= t;
    const bool tp = std::fabs(m.y - r.y) <= t, bt = std::fabs(m.y - (r.y + r.h)) <= t;
    if (tp && l) return Hit::NW; if (tp && rr) return Hit::NE; if (bt && l) return Hit::SW; if (bt && rr) return Hit::SE;
    if (l) return Hit::W; if (rr) return Hit::E; if (tp) return Hit::N; if (bt) return Hit::S;
    return Hit::Body;
}

// Snap the moving / resizing edges of `r` (logical) to: screen edges + centre lines, other panels' edges and
// centres, then the grid. Records guides for Draw. Shift (freeHand) disables everything.
RectL Editor::ApplySnap(const std::string& id, RectL r, bool moving, bool freeHand) {
    guides_.clear();
    if (freeHand || !settings.snap) return r;
    const float d = settings.snapDist;
    std::vector<std::pair<float, std::string>> xs, ys;
    const float W = screenWL_, H = screenHL_;
    xs.push_back({0.f, "EDGE"}); xs.push_back({W * 0.5f, "CENTRE"}); xs.push_back({W, "EDGE"});
    ys.push_back({0.f, "EDGE"}); ys.push_back({H * 0.5f, "CENTRE"}); ys.push_back({H, "EDGE"});
    for (auto& s : L_.Specs()) {
        if (s.id == id) continue; const Placement* p = L_.Find(s.id); if (!p) continue;
        xs.push_back({p->r.x, s.label}); xs.push_back({p->r.x + p->r.w, s.label}); xs.push_back({p->r.x + p->r.w * 0.5f, s.label});
        ys.push_back({p->r.y, s.label}); ys.push_back({p->r.y + p->r.h, s.label}); ys.push_back({p->r.y + p->r.h * 0.5f, s.label});
    }
    auto best = [&](const std::vector<float>& mine, const std::vector<std::pair<float, std::string>>& cand, float& shift, std::string& lab, float& at) {
        float bd = d + 1.f;
        for (float m : mine) for (auto& c : cand) { float dd = std::fabs(c.first - m); if (dd < bd) { bd = dd; shift = c.first - m; lab = c.second; at = c.first; } }
        return bd <= d;
    };
    float sx = 0, sy = 0, ax = 0, ay = 0; std::string lx, ly;
    if (moving) {
        const bool hx = best({r.x, r.x + r.w * 0.5f, r.x + r.w}, xs, sx, lx, ax);
        const bool hy = best({r.y, r.y + r.h * 0.5f, r.y + r.h}, ys, sy, ly, ay);
        if (hx) { r.x += sx; guides_.push_back({true, ax, lx}); } else r.x = Snap(r.x, settings.grid);
        if (hy) { r.y += sy; guides_.push_back({false, ay, ly}); } else r.y = Snap(r.y, settings.grid);
    } else {   // resizing: snap the right / bottom edge only (the dragged edge is normalised to E / S in Update)
        const bool hx = best({r.x + r.w}, xs, sx, lx, ax);
        const bool hy = best({r.y + r.h}, ys, sy, ly, ay);
        if (hx) { r.w += sx; guides_.push_back({true, ax, lx}); } else r.w = Snap(r.x + r.w, settings.grid) - r.x;
        if (hy) { r.h += sy; guides_.push_back({false, ay, ly}); } else r.h = Snap(r.y + r.h, settings.grid) - r.y;
    }
    return r;
}

void Editor::Nudge(const Input& in) {
    if (sel_.empty() || in.chatOpen) return;
    const float step = in.shift ? settings.grid : 1.f; float dx = 0, dy = 0;
    if (in.keyLeft) dx -= step; if (in.keyRight) dx += step; if (in.keyUp) dy -= step; if (in.keyDown) dy += step;
    if (dx == 0 && dy == 0) return;
    PushUndo(); Placement& p = L_.Get(sel_); p.r.x += dx; p.r.y += dy; L_.dirty_ = true;
}

void Editor::Update(const Input& in) {
    if (!on_) return;
    if (rail_ && rail_->ConsumeTabDragStarted()) PushUndo();
    if (rail_ && rail_->ConsumeTabMoved()) L_.dirty_ = true;
    // Positions are saved as 1080p logical pixels (screen / scale), never the raw pixels of this resolution.
    pxPerL_ = in.scale > 0 ? in.scale : 1.f; screenWL_ = in.screenW / pxPerL_; screenHL_ = in.screenH / pxPerL_;
    const ImVec2 m(in.mouse.x / pxPerL_, in.mouse.y / pxPerL_);
    // toolbar first
    for (auto& b : btns_) if (in.mouseClicked && in.mouse.x >= b.a.x && in.mouse.x < b.b.x && in.mouse.y >= b.a.y && in.mouse.y < b.b.y) { ToolbarClick(b.id, in); return; }
    Nudge(in);
    // rail panels: inner edge changes width; tab drag-reorder is handled by rail::Manager (SetTabEdit)
    if (!railDrag_.empty()) {
        if (!in.mouseDown) { railDrag_.clear(); L_.dirty_ = true; return; }
        const float dx = m.x - dragStart_.x;
        if (rail_) rail_->SetWidth(railDrag_, railStartW_ + (railLeft_ ? dx : -dx));
        return;
    }
    if (!dragging_ && in.mouseClicked && rail_ && railRect) {
        for (auto& s : L_.Specs()) {
            if (!(s.flags & kRailPanel) || !rail_->IsOpen(s.id)) continue;
            ImVec2 a, b; if (!railRect(s.id, a, b)) continue;
            const bool left = a.x < in.screenW * 0.5f; const float edge = left ? b.x : a.x;
            if (std::fabs(in.mouse.x - edge) <= 5.f * pxPerL_ && in.mouse.y >= a.y && in.mouse.y < b.y) {
                PushUndo(); railDrag_ = s.id; railLeft_ = left; railStartW_ = rail_->Width(s.id); dragStart_ = m; return;
            }
        }
    }
    if (!dragging_) {
        hover_.clear(); hit_ = Hit::None;
        // topmost = last registered that contains the mouse; edges get a 5 px tolerance
        for (auto it = L_.Specs().rbegin(); it != L_.Specs().rend(); ++it) {
            const Placement* p = L_.Find(it->id); if (!p) continue;
            if (it->flags & kRailPanel) continue;            // rail panels: width handle only (below)
            Hit h = HitTest(p->r, m, 5.f);
            if (h != Hit::None) { hover_ = it->id; hit_ = h; break; }
        }
        if (in.mouseClicked && !hover_.empty()) {
            const PanelSpec* s = L_.Spec(hover_);
            const bool resize = hit_ != Hit::Body && (s->flags & kResize);
            if (hit_ == Hit::Body && !(s->flags & kMove)) return;
            if (hit_ != Hit::Body && !resize) hit_ = Hit::Body;
            PushUndo(); sel_ = hover_; dragging_ = true; dragHit_ = hit_; dragStart_ = m; startRect_ = L_.Get(sel_).r;
        } else if (in.mouseClicked) sel_.clear();
        if (in.ctrl && in.wheel != 0.f && !hover_.empty()) {
            const PanelSpec* s = L_.Spec(hover_);
            if (!(s->flags & kNoScale)) { PushUndo(); Placement& p = L_.Get(hover_); p.scale = Clamp(std::round((p.scale + 0.05f * in.wheel) * 20.f) / 20.f, 0.75f, 1.5f); L_.dirty_ = true; }
        }
        return;
    }
    // dragging
    if (!in.mouseDown) {
        dragging_ = false; guides_.clear();
        const PanelSpec* s = L_.Spec(sel_);
        if (s && (s->flags & kDockSlot) && dragHit_ == Hit::Body) {      // dock slot dropped on another: swap
            for (auto& o : L_.Specs()) {
                if (o.id == sel_ || !(o.flags & kDockSlot)) continue;
                Placement& q = L_.Get(o.id);
                if (m.x >= q.r.x && m.x < q.r.x + q.r.w && m.y >= q.r.y && m.y < q.r.y + q.r.h) {
                    Placement& p = L_.Get(sel_); std::swap(p.dockIndex, q.dockIndex);
                    const RectL a = startRect_; p.r = q.r; q.r = a; break;   // VERIFY: the dock re-flows widths by dockIndex
                }
            }
        }
        L_.dirty_ = true; return;
    }
    const PanelSpec* s = L_.Spec(sel_); if (!s) { dragging_ = false; return; }
    const float dx = m.x - dragStart_.x, dy = m.y - dragStart_.y;
    RectL r = startRect_;
    if (dragHit_ == Hit::Body) { r.x += dx; r.y += dy; r = ApplySnap(sel_, r, true, in.shift); }
    else {
        const bool W_ = dragHit_ == Hit::W || dragHit_ == Hit::NW || dragHit_ == Hit::SW;
        const bool E_ = dragHit_ == Hit::E || dragHit_ == Hit::NE || dragHit_ == Hit::SE;
        const bool N_ = dragHit_ == Hit::N || dragHit_ == Hit::NE || dragHit_ == Hit::NW;
        const bool S_ = dragHit_ == Hit::S || dragHit_ == Hit::SE || dragHit_ == Hit::SW;
        if ((s->flags & kResizeW) && E_) r.w += dx;
        if ((s->flags & kResizeW) && W_) { r.x += dx; r.w -= dx; }
        if ((s->flags & kResizeH) && S_) r.h += dy;
        if ((s->flags & kResizeH) && N_) { r.y += dy; r.h -= dy; }
        if (E_ || S_) r = ApplySnap(sel_, r, false, in.shift);
        if (r.w < s->minW) { if (W_) r.x -= s->minW - r.w; r.w = s->minW; }
        if (r.h < s->minH) { if (N_) r.y -= s->minH - r.h; r.h = s->minH; }
        r.w = std::min(r.w, s->maxW); r.h = std::min(r.h, s->maxH);
    }
    // keep at least 24 logical px on screen
    r.x = Clamp(r.x, 24.f - r.w, screenWL_ - 24.f); r.y = Clamp(r.y, 0.f, screenHL_ - 24.f);
    L_.Get(sel_).r = r;
}

void Editor::ToolbarClick(int id, const Input& in) {
    switch (id) {
    case 1: settings.showGrid = !settings.showGrid; break;
    case 2: settings.snap = !settings.snap; break;
    case 3: Undo(); break;
    case 4:
        if (in.now < resetArmedUntil_) { PushUndo(); L_.ResetAll(); resetArmedUntil_ = 0.0; }
        else resetArmedUntil_ = in.now + settings.resetArm;
        break;
    case 5: if (onOpenDisplay) onOpenDisplay(); break;
    case 6: if (onOpenLayouts) onOpenLayouts(); break;
    case 7: Done(); break;
    }
}

// ============================================================================ Editor: draw
namespace {
constexpr float kChipH = 20.f, kChipPad = 8.f, kChipIcon = 12.f, kTbH = 40.f, kTbBtnH = 28.f, kGrip = 12.f;
ImU32 Brass(float t, float a = 1.f) { return st::Alloy(t, a); }
}

void Editor::DrawPanelFrame(Pen* dl, const PanelSpec& s, const Placement& p, int state, const Input& in) {
    // state: 0 idle, 1 hover, 2 selected
    const float k = in.scale; const Textures& t = GetTextures();
    const ImVec2 a(std::floor(p.r.x * k), std::floor(p.r.y * k)), b(std::floor((p.r.x + p.r.w) * k), std::floor((p.r.y + p.r.h) * k));
    const float r = std::floor(6.f * k);
    if (state == 2) st::DrawGlow(dl, a, b, r, st::kEmberHot, 0.35f);
    dl->AddRectFilled(a, b, state == 2 ? st::WithAlpha(st::kEmber, 0.09f) : st::WithAlpha(st::kIvory, 0.03f), r);
    dl->AddRect(a, b, state == 2 ? st::kEmberHot : Brass(state ? 0.92f : 0.72f, state ? 0.85f : 0.55f), r, 0, std::max(1.f, std::floor(k)));
    if (t.editFrame) {
        const ImU32 tint = state == 2 ? st::kEmberHot : Brass(state ? 0.86f : 0.74f, state ? 1.f : 0.8f);
        st::DrawNineSlice(dl, t.editFrame, ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), 24, 24, 8, tint);
    }
    // name chip: inside the top-left when the panel is tall enough, else just above it
    char sc[16]; std::snprintf(sc, sizeof sc, "%d%%", (int)std::lround(p.scale * 100.f));
    ImFont* fb = st::BodyFont(true); ImFont* fn = st::NumFont();
    const float ch = std::floor(kChipH * k), pad = std::floor(kChipPad * k), is = std::floor(kChipIcon * k);
    const float lw = st::MeasureText(fb, 10.5f * k, s.label.c_str()).x, nw = (s.flags & kNoScale) ? 0.f : st::MeasureText(fn, 10.f * k, sc).x + std::floor(8 * k);
    const float cw = std::floor(pad + is + 5 * k + lw + nw + pad);
    const ImVec2 ca(a.x + std::floor(6 * k), (b.y - a.y) > 60 * k ? a.y + std::floor(4 * k) : a.y - ch - std::floor(3 * k));
    const ImVec2 cb(ca.x + cw, ca.y + ch);
    ImTextureID chipTex = state == 2 ? t.editChip : t.editChipIdle;
    if (chipTex) st::DrawNineSlice(dl, chipTex, ca, cb, 24, 20, 9);
    else dl->AddRectFilled(ca, cb, state == 2 ? st::kEmber : st::kGlassDeep, std::floor(6 * k));
    const ImU32 onEmber = st::RGBA(0x2A, 0x14, 0x08);
    DrawIcon(dl, s.icon, ImVec2(ca.x + pad, ca.y + (ch - is) * 0.5f), is, state == 2 ? onEmber : Brass(0.86f));
    st::DrawText(dl, ImVec2(ca.x + pad + is + 5 * k, ca.y + ch * 0.5f), s.label.c_str(), fb, 10.5f * k, state == 2 ? onEmber : st::kIvory, "lm");
    if (nw > 0) st::DrawText(dl, ImVec2(ca.x + pad + is + 5 * k + lw + 8 * k, ca.y + ch * 0.5f), sc, fn, 10.f * k, state == 2 ? st::RGBA(0x5A, 0x2A, 0x10) : Brass(0.8f), "lm");
    if (state != 2) return;
    // grips + readout
    const float g = std::floor(kGrip * k);
    if (t.resizeGrip && (s.flags & kResize)) {
        dl->AddImage(t.resizeGrip, ImVec2(b.x - g + 2, b.y - g + 2), ImVec2(b.x + 2, b.y + 2), ImVec2(0, 0), ImVec2(1, 1), st::kEmberHot);
        dl->AddImage(t.resizeGrip, ImVec2(a.x - 2, b.y - g + 2), ImVec2(a.x - 2 + g, b.y + 2), ImVec2(1, 0), ImVec2(0, 1), st::kEmberHot);   // mirrored
    }
    char rd[64]; std::snprintf(rd, sizeof rd, "%.0f x %.0f   x %.0f  y %.0f", p.r.w, p.r.h, p.r.x, p.r.y);
    const float rw = st::MeasureText(fn, 10.f * k, rd).x + 16 * k;
    const ImVec2 ra(std::floor(b.x - rw), std::floor(b.y + 6 * k)), rb(b.x, std::floor(b.y + 26 * k));
    dl->AddRectFilled(ra, rb, st::RGBA(10, 12, 26, 235), std::floor(5 * k)); dl->AddRect(ra, rb, st::WithAlpha(st::kEmber, 0.8f), std::floor(5 * k));
    st::DrawText(dl, ImVec2((ra.x + rb.x) * 0.5f, (ra.y + rb.y) * 0.5f), rd, fn, 10.f * k, st::kEmberHot, "mm");
}

void Editor::DrawToolbar(Pen* dl, const Input& in) {
    const float k = in.scale; btns_.clear();
    struct B { int id; const char* label; UIcon icon; int kind; };   // kind 0 secondary, 1 on, 2 primary, 3 danger
    const bool armed = in.now < resetArmedUntil_;
    char gridLabel[16]; std::snprintf(gridLabel, sizeof gridLabel, "Grid %.0f", settings.grid);
    const B items[] = { {1, gridLabel, UIcon::Grid, settings.showGrid ? 1 : 0}, {2, "Snap", UIcon::Snap, settings.snap ? 1 : 0}, {3, "", UIcon::Undo, 0},
                        {4, armed ? "Reset all?" : "Reset", UIcon::Reset, armed ? 3 : 0}, {5, "Display", UIcon::Eye, 0}, {6, "Layouts", UIcon::Layers, 0}, {7, "Done", UIcon::Done, 2} };
    ImFont* fb = st::BodyFont(true); ImFont* fh = st::HeaderFont();
    const float h = std::floor(kTbH * k), bh = std::floor(kTbBtnH * k), pad = std::floor(8 * k), gap = std::floor(6 * k), is = std::floor(14 * k);
    const float titleW = st::MeasureText(fh, 13 * k, "EDIT MODE").x * 1.09f + std::floor(36 * k);
    std::vector<float> w; float W = titleW + 2 * pad;
    for (auto& b : items) { float bw = *b.label ? st::MeasureText(fb, 11 * k, b.label).x + is + std::floor(6 * k) + std::floor(22 * k) : std::floor(30 * k); w.push_back(bw); W += bw + gap; }
    W += 3 * std::floor(9 * k);   // separators
    const float x0 = std::floor(in.screenW * 0.5f - W * 0.5f), y0 = std::floor(10 * k);
    st::DrawGlass(dl, ImVec2(x0, y0), ImVec2(x0 + W, y0 + h), std::floor(10 * k));
    DrawIcon(dl, UIcon::Move, ImVec2(x0 + pad + 4 * k, y0 + h * 0.5f - 8 * k), std::floor(16 * k), st::kEmberHot);
    st::DrawText(dl, ImVec2(x0 + pad + 26 * k, y0 + h * 0.5f), "EDIT MODE", fh, 13 * k, Brass(0.82f), "lm", false, 0.09f);
    float x = x0 + pad + titleW; const float by = std::floor(y0 + (h - bh) * 0.5f);
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
        if (i == 0 || i == 2 || i == 6) { dl->AddLine(ImVec2(x + 4 * k, y0 + 9 * k), ImVec2(x + 4 * k, y0 + h - 9 * k), Brass(0.6f, 0.45f)); x += std::floor(9 * k); }
        const B& b = items[i]; const ImVec2 a(x, by), c(x + w[i], by + bh); const float r = std::floor(6 * k);
        const bool hov = in.mouse.x >= a.x && in.mouse.x < c.x && in.mouse.y >= a.y && in.mouse.y < c.y;
        ImU32 fill, rim, col;
        switch (b.kind) {
        case 2:  fill = st::WithAlpha(hov ? st::kEmberHot : st::kEmber, 0.95f); rim = Brass(0.92f, 0.9f); col = st::RGBA(0x2A, 0x14, 0x08); break;
        case 1:  fill = st::WithAlpha(st::kEmber, 0.18f); rim = st::WithAlpha(st::kEmber, 0.85f); col = st::kEmberHot; break;
        case 3:  fill = st::WithAlpha(st::kDanger, 0.16f); rim = st::WithAlpha(st::kDanger, 0.8f); col = st::RGBA(0xFF, 0xC2, 0xB4); break;
        default: fill = hov ? st::RGBA(30, 32, 52, 235) : st::RGBA(14, 16, 32, 225); rim = Brass(0.62f, 0.7f); col = hov ? st::kIvory : Brass(0.86f); break;
        }
        dl->AddRectFilled(a, c, fill, r); dl->AddRect(a, c, rim, r, 0, std::max(1.f, std::floor(k)));
        if (*b.label) {
            const float lw = st::MeasureText(fb, 11 * k, b.label).x, tw = is + 6 * k + lw, sx = std::floor((a.x + c.x - tw) * 0.5f);
            DrawIcon(dl, b.icon, ImVec2(sx, (a.y + c.y - is) * 0.5f), is, col);
            st::DrawText(dl, ImVec2(sx + is + 6 * k, (a.y + c.y) * 0.5f), b.label, fb, 11 * k, col, "lm");
        } else DrawIcon(dl, b.icon, ImVec2((a.x + c.x - is) * 0.5f, (a.y + c.y - is) * 0.5f), is, col);
        btns_.push_back({a, c, b.id}); x += w[i] + gap;
    }
    // hint line (keycaps): Drag move · Corner resize · Shift no snap · Ctrl+Wheel panel scale · Esc done
    const char* hint = "Drag  move     Corner  resize     Rail tab  reorder     Shift  no snap     Ctrl+Wheel  scale     Esc  done";
    ImFont* fbody = st::BodyFont(); const float hw = st::MeasureText(fbody, 10.5f * k, hint).x + 24 * k;
    const ImVec2 ha(std::floor(in.screenW * 0.5f - hw * 0.5f), y0 + h + std::floor(8 * k)), hb(ha.x + hw, ha.y + std::floor(30 * k));
    dl->AddRectFilled(ha, hb, st::RGBA(10, 12, 26, 200), std::floor(8 * k)); dl->AddRect(ha, hb, Brass(0.6f, 0.35f), std::floor(8 * k));
    st::DrawText(dl, ImVec2(ha.x + 12 * k, (ha.y + hb.y) * 0.5f), hint, fbody, 10.5f * k, st::kMuted, "lm");   // TODO: keycap_9slice per key (see gen_edit.py hintline)
}

void Editor::Draw(Pen* dl, const Input& in) {
    if (!on_ || !dl) return;
    const float k = in.scale;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(in.screenW, in.screenH), st::RGBA(4, 5, 12, (unsigned)(255 * settings.dim)));
    if (settings.showGrid) {
        const float step = settings.grid * k; int i = 0;
        for (float x = 0; x < in.screenW; x += step, ++i) dl->AddLine(ImVec2(std::floor(x), 0), ImVec2(std::floor(x), in.screenH), Brass(0.8f, (i % settings.major) != 0 ? 0.05f : 0.11f));
        i = 0;
        for (float y = 0; y < in.screenH; y += step, ++i) dl->AddLine(ImVec2(0, std::floor(y)), ImVec2(in.screenW, std::floor(y)), Brass(0.8f, (i % settings.major) != 0 ? 0.05f : 0.11f));
    }
    for (auto& s : L_.Specs()) {
        if (s.flags & kRailPanel) {
            ImVec2 a, b; if (railRect && railRect(s.id, a, b)) { Placement tmp; tmp.r = { a.x / k, a.y / k, (b.x - a.x) / k, (b.y - a.y) / k }; DrawPanelFrame(dl, s, tmp, 0, in); }
            continue;
        }
        const Placement* p = L_.Find(s.id); if (!p) continue;
        if (dragging_ && s.id == sel_) {   // ghost where it was
            const ImVec2 a(std::floor(startRect_.x * k), std::floor(startRect_.y * k)), b(std::floor((startRect_.x + startRect_.w) * k), std::floor((startRect_.y + startRect_.h) * k));
            for (float x = a.x; x < b.x; x += 10 * k) { dl->AddLine(ImVec2(x, a.y), ImVec2(std::min(b.x, x + 6 * k), a.y), Brass(0.7f, 0.5f)); dl->AddLine(ImVec2(x, b.y), ImVec2(std::min(b.x, x + 6 * k), b.y), Brass(0.7f, 0.5f)); }
            for (float y = a.y; y < b.y; y += 10 * k) { dl->AddLine(ImVec2(a.x, y), ImVec2(a.x, std::min(b.y, y + 6 * k)), Brass(0.7f, 0.5f)); dl->AddLine(ImVec2(b.x, y), ImVec2(b.x, std::min(b.y, y + 6 * k)), Brass(0.7f, 0.5f)); }
        }
        DrawPanelFrame(dl, s, *p, s.id == sel_ ? 2 : (s.id == hover_ ? 1 : 0), in);
    }
    for (auto& g : guides_) {   // ember dashed snap guides
        const float pos = std::floor(g.pos * k);
        if (g.vertical) for (float y = 0; y < in.screenH; y += 16 * k) dl->AddLine(ImVec2(pos, y), ImVec2(pos, std::min(in.screenH, y + 10 * k)), st::WithAlpha(st::kEmberHot, 0.9f), std::max(1.f, std::floor(k)));
        else            for (float x = 0; x < in.screenW; x += 16 * k) dl->AddLine(ImVec2(x, pos), ImVec2(std::min(in.screenW, x + 10 * k), pos), st::WithAlpha(st::kEmberHot, 0.9f), std::max(1.f, std::floor(k)));
    }
    DrawToolbar(dl, in);
}

// ============================================================================ settings / commands
void Editor::SaveSettings(const Setter& set) const {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", settings.grid);     set("edit.grid", b);
    set("edit.major", std::to_string(settings.major));
    std::snprintf(b, sizeof b, "%.0f", settings.snapDist); set("edit.snapDist", b);
    set("edit.snap", settings.snap ? "1" : "0");
    set("edit.showGrid", settings.showGrid ? "1" : "0");
    std::snprintf(b, sizeof b, "%.2f", settings.dim);      set("edit.dim", b);
}
void Editor::LoadSettings(const Getter& get) {
    float f; bool b;
    if (const char* v = get("edit.grid"))     if (ParseFloat(v, f)) settings.grid = Clamp(f, 2.f, 64.f);
    if (const char* v = get("edit.major"))    settings.major = std::max(1, std::atoi(v));
    if (const char* v = get("edit.snapDist")) if (ParseFloat(v, f)) settings.snapDist = Clamp(f, 0.f, 32.f);
    if (const char* v = get("edit.snap"))     if (ParseOnOff(v, b)) settings.snap = b;
    if (const char* v = get("edit.showGrid")) if (ParseOnOff(v, b)) settings.showGrid = b;
    if (const char* v = get("edit.dim"))      if (ParseFloat(v, f)) settings.dim = Clamp(f, 0.f, 0.8f);
}

std::string Editor::Command(const std::string& args, bool* changed) {
    const auto a = Split(Lower(args)); const std::string c = a.empty() ? "toggle" : a[0];
    std::ostringstream o; bool b;
    auto touch = [&] { if (changed != nullptr) *changed = true; };
    if (c == "toggle") { if (on_) Done(); else Begin(); o << "edit: " << (on_ ? "on (Esc or /fpui edit to finish)" : "off, saved"); }
    else if (c == "on")   { Begin(); o << "edit: on"; }
    else if (c == "off" || c == "done") { Done(); o << "edit: off, saved"; }
    else if (c == "cancel") { Cancel(); o << "edit: cancelled, layout restored"; }
    else if (c == "undo") { Undo(); o << "edit: undo (" << undo_.size() << " left)"; }
    else if (c == "reset") {
        if (a.size() >= 2 && a[1] != "all") { if (!L_.Spec(a[1])) return "edit: unknown panel '" + a[1] + "'"; L_.Reset(a[1]); o << "edit: " << a[1] << " reset"; }
        else { PushUndo(); L_.ResetAll(); o << "edit: all panels reset (/fpui edit undo to go back)"; }
    }
    else if (c == "grid" && a.size() >= 2) {
        float f;
        if (ParseOnOff(a[1], b)) settings.showGrid = b;
        else if (ParseFloat(a[1], f)) settings.grid = Clamp(f, 2.f, 64.f);
        else return "usage: /fpui edit grid <px>|on|off";
        touch();
        o << "edit: grid " << settings.grid << (settings.showGrid ? " (shown)" : " (hidden)");
    }
    else if (c == "snap" && a.size() >= 2 && ParseOnOff(a[1], b)) { settings.snap = b; touch(); o << "edit: snap " << (b ? "on" : "off"); }
    else if (c == "scale" && a.size() >= 3) {
        float f; if (!L_.Spec(a[1]) || !ParseFloat(a[2], f)) return "usage: /fpui edit scale <panel> <0.75-1.5>";
        L_.Get(a[1]).scale = Clamp(f, 0.75f, 1.5f); L_.dirty_ = true; o << "edit: " << a[1] << " scale " << L_.Get(a[1]).scale;
    }
    else if (c == "list") { for (auto& s : L_.Specs()) { auto p = L_.Find(s.id); o << "  " << s.id; if (p) o << "  " << p->r.x << "," << p->r.y << "  " << p->r.w << "x" << p->r.h << "  " << p->scale << "x"; o << "\n"; } }
    else return "usage: /fpui edit [on|off|cancel|undo|reset [panel|all]|grid <px>|on|off|snap on|off|scale <panel> <x>|list]";
    return o.str();
}

} // namespace farplaneui::ember::usab::edit
