#pragma once
#include <cmath>
#include <algorithm>
#include "input/ds_input.hpp"
#include "../../wup/third_party/wupstream/wupstream.h"
namespace ds::net {
// Measured against gravity during independent pitch/roll turns in the guided
// hardware recording (55.45 and 100.86 degrees). The factory speed byte alone
// underestimated these by 6.48x and 6.26x; its physical units are undocumented.
inline constexpr float kGamePadMeasuredGyroGain = 6.4f;
inline DsMotionState gamepad_motion(const wupstream_input_t& input) {
    DsMotionState out;
    const auto* c=input.motion_calibration;
    if ((input.motion_calibration_valid&3)!=3 || !input.motion_sampled_us || c[12]<=0 || c[12]>255) return out;
    float a[3],g[3];
    for(int i=0;i<3;++i) {
        if(c[i]<-32768 || c[i]>32767 || c[i+3]<-32768 || c[i+3]>32767 ||
           c[i+6]<-8388608 || c[i+6]>8388607 || c[i+9]<-8388608 || c[i+9]>8388607) return out;
        const int da=c[i+3]-c[i],dg=c[i+9]-c[i+6];
        if (std::abs(da)<1000 || std::abs(dg)<1000) return out;
        a[i]=(input.accel[i]-c[i])*9.80665f/std::abs(da);
        g[i]=(input.gyro[i]-c[i+6])*(c[12]*0.01745329252f*kGamePadMeasuredGyroGain)/std::abs(dg);
    }
    // Measured with six gravity poses and three directed rotations on hardware.
    // UIC accel (0,1,2) -> SDL (-1,-2,+0); gyro -> (+1,+2,+0).
    // SDL controller frame: x right, y out of the face, z towards the player.
    out.present=true; out.sampled_us=input.motion_sampled_us;
    out.accel_x=-a[1]; out.accel_y=-a[2]; out.accel_z=a[0];
    out.gyro_x=g[1]; out.gyro_y=g[2]; out.gyro_z=g[0];
    return out;
}

// Temperature-dependent zero is learned in RAM from a stable interval. This
// subtracts a constant offset; it never averages or delays the live turn rate.
// Once learned, gameplay cannot continually redefine a slow turn as "still".
class GamePadMotion {
public:
    DsMotionState sample(const wupstream_input_t& input, bool menu) {
        auto out = gamepad_motion(input);
        if (!out.present) return out;
        if (out.sampled_us != last_) {
            last_ = out.sampled_us;
            if (!calibrated_ || menu) observe(out);
        }
        out.gyro_x -= bias_[0]; out.gyro_y -= bias_[1]; out.gyro_z -= bias_[2];
        return out;
    }
private:
    void observe(const DsMotionState& s) {
        const float values[] = {s.gyro_x,s.gyro_y,s.gyro_z,s.accel_x,s.accel_y,s.accel_z};
        bool stable = count_ != 0;
        const float gravity = std::sqrt(s.accel_x*s.accel_x+s.accel_y*s.accel_y+s.accel_z*s.accel_z);
        const bool near_rest = std::abs(gravity-9.80665f)<0.5f &&
            std::abs(s.gyro_x)<0.2f && std::abs(s.gyro_y)<0.2f && std::abs(s.gyro_z)<0.2f;
        for (int i=0;i<6;++i) {
            const float lo = std::min(low_[i],values[i]), hi = std::max(high_[i],values[i]);
            if (hi-lo > (i<3 ? 0.04f : 0.35f)) stable=false;
        }
        if (!near_rest) { count_=0; return; }
        if (!stable || uint32_t(s.sampled_us-start_)>2000000u) {
            count_=0; start_=s.sampled_us;
            for(int i=0;i<6;++i) low_[i]=high_[i]=values[i];
            for(auto& sum:sum_) sum=0;
        }
        for(int i=0;i<6;++i) { low_[i]=std::min(low_[i],values[i]); high_[i]=std::max(high_[i],values[i]); }
        for(int i=0;i<3;++i) sum_[i]+=values[i];
        ++count_;
        if (count_>=30 && uint32_t(s.sampled_us-start_)>=750000u) {
            for(int i=0;i<3;++i) bias_[i]=float(sum_[i]/count_);
            calibrated_=true; count_=0;
        }
    }
    bool calibrated_=false;
    uint32_t last_=0,start_=0,count_=0;
    float bias_[3]{},low_[6]{},high_[6]{};
    double sum_[3]{};
};
}
