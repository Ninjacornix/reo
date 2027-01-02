#include "runtime/gs/performance.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace reo::performance;
static unsigned checks = 0;
static void require(bool value) {
    ++checks;
    if (!value) throw std::runtime_error("Performance meter check failed");
}
// Presentation warp: the camera halfway between the shown update and the next one.
static void warpChecks() {
    const float ahead[3] = {0, 0, 1};
    const auto show = [&](float eyeX, float subjectX, bool wall, uint64_t tick) {
        const float eye[3] = {eyeX, 0, 0}, subject[3] = {subjectX, 0, 0};
        warp::publish(eye, ahead, 40.f, false, subject, wall, tick);
    };
    const auto halfway = [](uint64_t tick, warp::Result& out) {
        const auto shown = warp::shown_serial(tick);
        return shown && warp::compute(true, shown + warp::lag(), true, out);
    };
    warp::Result out;
    require(!warp::shown_serial(100));
    show(0, 0, false, 100);
    show(10, 0, false, 102);
    show(30, 0, false, 104);
    // Two updates between a camera and its picture, however far the host is behind.
    require(warp::shown_serial(104) == 1 && warp::shown_serial(106) == 2 && !warp::shown_serial(102));
    require(halfway(104, out) && std::fabs(std::fabs(out.rows[3]) - 5.f) < .01f);
    require(halfway(106, out) && std::fabs(std::fabs(out.rows[3]) - 10.f) < .01f);
    require(!warp::compute(false, warp::shown_serial(106) + warp::lag(), true, out)); // A new frame.
    // The camera follows a walking character: no motion around it is left to interpolate.
    show(40, 10, false, 106);
    show(50, 20, false, 108);
    require(halfway(110, out) && std::fabs(out.rows[3]) < .01f);
    // Without the next update the motion is extrapolated, except next to a wall.
    require(halfway(112, out));
    show(70, 20, true, 110);
    require(!halfway(114, out));
    warp::clear();
    require(!warp::shown_serial(200));
}
int main() try {
    UpdateTracker tracker;
    require(tracker.observe(0));
    require(!tracker.observe(0)); // Other actors in the same guest frame.
    require(tracker.observe(1));
    require(!tracker.observe(1));
    require(tracker.observe(0xffffffffu));
    require(tracker.observe(0)); // Wrap/reset counts once, not billions of updates.
    require(!tracker.observe(0));
    Meter display;
    display.sample(0, 0, 0);
    auto reading = display.sample(1000000000ull, 60, 30);
    require(reading.fps == 600 && reading.frameMs == 167 && reading.ups == 300);
    reading = display.sample(2000000000ull, 120, 30);
    require(reading.fps == 600 && reading.frameMs == 167 && reading.ups == 0);
    reading = display.sample(3000000000ull, 150, 60);
    require(reading.fps == 300 && reading.frameMs == 333 && reading.ups == 300);
    reading = display.sample(6000000000ull, 151, 61);
    require(reading.fps == 3 && reading.frameMs == 30000 && reading.ups == 3);
    Meter warming;
    require(warming.sample(100, 0, 0).fps == 0);
    require(warming.sample(200000100, 12, 6).fps == 0);
    reading = warming.sample(1000000100, 60, 30);
    require(reading.fps == 600 && reading.ups == 300);
    warpChecks();
    std::cout << "PASS " << checks << " performance checks\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n'; return 1;
}
