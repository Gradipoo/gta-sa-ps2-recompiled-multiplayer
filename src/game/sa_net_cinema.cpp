// [sa fork] See sa_net_cinema.h.
#include "game/sa_net_cinema.h"

#include "game/sa_camview.h"
#include "game/sa_controls.h"
#include "game/sa_net_world.h"
#include "util/clock.h"
#include "util/strfmt.h"

#include <algorithm>
#include <iterator>

namespace gtasa::net::cinema
{
    namespace
    {
        using namespace world;
        constexpr uint32_t kZoomBumper = 0, kZoomMiddle = 2, kZoomCinema = 5;
        constexpr double kStandsMs = 500.0; // no frame for so long (a menu, a loading screen): the camera is the game's again

        sa_net::Shots g_shots;
        bool g_tells = false;

        sa_net::CarView g_view;
        int32_t g_car = 0; // 0: follows nobody
        double g_at = 0;
        int g_ownZoom = -1; // what the passenger had chosen, -1: nothing to give back

        uint32_t activeCam() { return a::kTheCamera + 0x174u + a::kCamStride * std::min(2u, static_cast<uint32_t>(sa_guest::rd8(a::kCamActiveIndex))); }
        // The passenger's own view goes on below the driver's. From the bumper the game does not draw the car one sits in, and its own cinematic
        // camera would go on cutting: the plain view behind the car meanwhile. The camera button still counts, for afterwards.
        void quietOwn()
        {
            if (const uint32_t zoom = rd32(a::kCamCarZoom); zoom == kZoomBumper || zoom == kZoomCinema)
                g_ownZoom = static_cast<int>(zoom), sa_guest::wr32(a::kCamCarZoom, kZoomMiddle);
        }
        void giveBack()
        {
            if (g_ownZoom >= 0 && rd32(a::kCamCarZoom) == kZoomMiddle)
                sa_guest::wr32(a::kCamCarZoom, static_cast<uint32_t>(g_ownZoom));
            g_ownZoom = -1;
        }
    }

    void tell(uint32_t car, sa_net::PlayerState &me)
    {
        me.shows = false;
        // the first: the game wants it in this frame (cleared at the start of each); the second: a shot really runs, not a scope or a script's camera
        if (car && sa_guest::rd8(a::kCamCinemaWanted) && sa_guest::rd8(a::kCamCinemaRuns))
            if (const camview::View v = camview::readView(); v.ok)
            {
                float at[3];
                entityPosition(car, at);
                sa_net::CarView &c = me.view;
                for (int k = 0; k < 3; ++k)
                    c.off[k] = v.pos[k] - at[k], c.front[k] = v.fwd[k], c.up[k] = v.up[k];
                c.fov = rdf(activeCam() + a::kCamFov);
                me.shows = sa_net::CarView::unit(c.front) && sa_net::CarView::unit(c.up) && c.valid();
                if (me.shows)
                    c.shot = g_shots.number(v.mode, v.pos, c);
            }
        if (!me.shows)
            g_shots.stop();
        g_tells = me.shows;
    }

    void follow(const sa_net::PlayerState *driver, int32_t car, double now)
    {
        if (driver && driver->shows && carOf(car))
            g_view = driver->view, g_car = car, g_at = now, quietOwn();
        else if (g_car)
            g_car = 0, giveBack();
    }

    bool camera(float src[3], float front[3], float up[3], float &fov)
    {
        const uint32_t car = g_car ? carOf(g_car) : 0;
        if (!car || sa_clock::nowMsF() - g_at > kStandsMs)
            return false;
        // who leans out with a gun has to aim; a script's camera (fixed, or with the black bars) is the game's business
        constexpr int kFixed = 15, kFlyby = 17, kAimFromCar = 55;
        const int mode = sa_guest::rd16s(activeCam() + 0xCu);
        if (mode == kFixed || mode == kFlyby || mode == kAimFromCar || controls::driveByRunning() || sa_guest::rd8(a::kTheCamera + a::kCamBars))
            return false;
        float at[3];
        entityPosition(car, at);
        for (int k = 0; k < 3; ++k)
            src[k] = at[k] + g_view.off[k];
        std::copy(std::begin(g_view.front), std::end(g_view.front), front), std::copy(std::begin(g_view.up), std::end(g_view.up), up);
        fov = g_view.fov;
        return true;
    }

    std::string report()
    {
        // cinema=tells,follows (a car's handle),the shot's number,the own view kept for afterwards
        return sa_str::fmt<96>(" cinema=%d,%d,%d,%d", g_tells ? 1 : 0, g_car, g_car ? g_view.shot : 0, g_ownZoom);
    }
}
