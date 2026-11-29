#pragma once
#include <cmath>
#include "input/ds_input.hpp"
#include "../../wup/third_party/wupstream/wupstream.h"
namespace ds::net {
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
        g[i]=(input.gyro[i]-c[i+6])*(c[12]*0.01745329252f)/std::abs(dg);
    }
    // Measured with six gravity poses and three directed rotations on hardware.
    // UIC accel (0,1,2) -> SDL (-1,-2,+0); gyro -> (+1,+2,+0).
    // SDL controller frame: x right, y out of the face, z towards the player.
    out.present=true; out.sampled_us=input.motion_sampled_us;
    out.accel_x=-a[1]; out.accel_y=-a[2]; out.accel_z=a[0];
    out.gyro_x=g[1]; out.gyro_y=g[2]; out.gyro_z=g[0];
    return out;
}
}
