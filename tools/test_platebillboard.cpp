// Tests for src/platebillboard.hpp: a plate moved into the 3D scene must still land on the pixels the flat plate used.
#include "platebillboard.hpp"

#include <cmath>
#include <cstdio>

namespace
{
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }
    struct Mat
    {
        float _11, _12, _13, _14, _21, _22, _23, _24, _31, _32, _33, _34, _41, _42, _43, _44;
    };
    namespace bb = farplaneui::platebb;

    // A look-at view (left-handed, row vectors) from eye to target with world up (0, -1, 0): the game's up is -Y.
    auto LookAt(bb::Vec3 eye, bb::Vec3 at) -> Mat
    {
        auto norm = [](bb::Vec3 a) {
            const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
            return bb::Vec3{a.x / l, a.y / l, a.z / l};
        };
        auto cross = [](bb::Vec3 a, bb::Vec3 b) { return bb::Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
        auto dot   = [](bb::Vec3 a, bb::Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        const bb::Vec3 z = norm({at.x - eye.x, at.y - eye.y, at.z - eye.z});
        const bb::Vec3 x = norm(cross({0, -1, 0}, z));
        const bb::Vec3 y = cross(z, x);
        return Mat{x.x, y.x, z.x, 0, x.y, y.y, z.y, 0, x.z, y.z, z.z, 0, -dot(x, eye), -dot(y, eye), -dot(z, eye), 1};
    }
    auto Perspective(float fovY, float aspect, float zn, float zf) -> Mat
    {
        const float ys = 1.0f / std::tan(fovY * 0.5f), xs = ys / aspect;
        return Mat{xs, 0, 0, 0, 0, ys, 0, 0, 0, 0, zf / (zf - zn), 1, 0, 0, -zn * zf / (zf - zn), 0};
    }
    // The same projection as mod::ProjectToScreen.
    auto Project(const Mat& v, const Mat& p, float W, float H, bb::Vec3 a, float& sx, float& sy) -> bool
    {
        const float vx = a.x * v._11 + a.y * v._21 + a.z * v._31 + v._41;
        const float vy = a.x * v._12 + a.y * v._22 + a.z * v._32 + v._42;
        const float vz = a.x * v._13 + a.y * v._23 + a.z * v._33 + v._43;
        const float cx = vx * p._11 + vy * p._21 + vz * p._31 + p._41;
        const float cy = vx * p._12 + vy * p._22 + vz * p._32 + p._42;
        const float cw = vx * p._14 + vy * p._24 + vz * p._34 + p._44;
        if (cw <= 0.01f)
            return false;
        sx = (cx / cw + 1.0f) * 0.5f * W;
        sy = (1.0f - cy / cw) * 0.5f * H;
        return true;
    }
    auto Near(float a, float b, float tol) -> bool { return std::fabs(a - b) <= tol; }
} // namespace

int main()
{
    const float W = 1920, H = 1080;
    const Mat proj = Perspective(0.9f, W / H, 0.5f, 500.0f);
    const bb::Vec3 eye{10, -6, 20}, mob{40, -2, 55};
    const Mat view = LookAt(eye, {30, -3, 40});

    const bb::Vec3 e = bb::Eye(view);
    Check(Near(e.x, eye.x, 1e-3f) && Near(e.y, eye.y, 1e-3f) && Near(e.z, eye.z, 1e-3f), "eye from the view matrix");

    float ax = 0, ay = 0;
    Check(Project(view, proj, W, H, mob, ax, ay), "the mob is on screen");
    const bb::Frame f = bb::MakeFrame(view, proj, W, H, mob, 1.0f);
    Check(f.ok, "frame made");
    // Every corner of a 120 x 30 px plate sitting 40 px above the anchor projects back to the same pixels.
    const float offs[4][2] = {{-60, -70}, {60, -70}, {60, -40}, {-60, -40}};
    for (const auto& o : offs)
    {
        float px = 0, py = 0;
        const bool on = Project(view, proj, W, H, bb::At(f, o[0], o[1]), px, py);
        Check(on && Near(px, ax + o[0], 0.05f) && Near(py, ay + o[1], 0.05f), "corner lands on the flat plate's pixel");
    }
    // The pulled anchor is nearer the camera by `pull`, on the same sight line.
    const auto dist = [](bb::Vec3 a, bb::Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); };
    Check(Near(dist(eye, mob) - dist(eye, f.origin), 1.0f, 1e-3f), "pulled one yalm toward the camera");
    float ox = 0, oy = 0;
    Project(view, proj, W, H, f.origin, ox, oy);
    Check(Near(ox, ax, 0.05f) && Near(oy, ay, 0.05f), "the pulled anchor stays on the same pixel");

    // A mob right next to the camera is pulled at most half the way.
    const bb::Vec3 close{eye.x + 0.5f, eye.y, eye.z + 0.5f};
    const bb::Frame c = bb::MakeFrame(view, proj, W, H, close, 5.0f);
    Check(c.ok && Near(dist(eye, c.origin), dist(eye, close) * 0.5f, 1e-3f), "pull capped at half the distance");

    // Behind the camera, or with no usable projection: no frame.
    Check(!bb::MakeFrame(view, proj, W, H, {eye.x - 20, eye.y, eye.z - 30}, 1.0f).ok, "behind the camera");
    Check(!bb::MakeFrame(view, Mat{}, W, H, mob, 1.0f).ok, "empty projection");
    Check(!bb::MakeFrame(view, proj, 0.0f, H, mob, 1.0f).ok, "no screen");

    std::printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
