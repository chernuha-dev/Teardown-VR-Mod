// SPDX-License-Identifier: MIT
#include "tdvr_engine_camera.h"
#include <cmath>
#include <cstring>
#include <limits>

namespace {
bool convert(const TdvrMatrix& input, float (&output)[16]) {
    for (int row = 0; row < 4; ++row) for (int column = 0; column < 4; ++column) {
        const double value = input.m[row * 4 + column];
        if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) return false;
        output[column * 4 + row] = static_cast<float>(value);
    }
    return true;
}
}

TdvrResult tdvr_engine_camera_pose(const TdvrEngineCameraMatrices& camera,TdvrPose* output) {
    if (!output) return TDVR_INVALID_ARGUMENT;
    const auto& v = camera.view;
    for (float value : v) if (!std::isfinite(value)) return TDVR_INVALID_ARGUMENT;
    if (std::abs(v[3]) > 1e-6 || std::abs(v[7]) > 1e-6 || std::abs(v[11]) > 1e-6 || std::abs(v[15]-1) > 1e-6)
        return TDVR_INVALID_ARGUMENT;
    double r[3][3]{};
    for (unsigned row = 0; row < 3; ++row) for (unsigned column = 0; column < 3; ++column) r[row][column] = v[row*4+column];
    for (unsigned a = 0; a < 3; ++a) for (unsigned b = 0; b < 3; ++b) {
        double dot = 0;
        for (unsigned k = 0; k < 3; ++k) dot += r[k][a]*r[k][b];
        if (std::abs(dot-(a == b ? 1 : 0)) > 1e-4) return TDVR_INVALID_ARGUMENT;
    }
    const double determinant = r[0][0]*(r[1][1]*r[2][2]-r[1][2]*r[2][1])
        - r[0][1]*(r[1][0]*r[2][2]-r[1][2]*r[2][0])+r[0][2]*(r[1][0]*r[2][1]-r[1][1]*r[2][0]);
    if (std::abs(determinant-1) > 1e-4) return TDVR_INVALID_ARGUMENT;
    TdvrPose pose{};
    for (unsigned row = 0; row < 3; ++row)
        for (unsigned k = 0; k < 3; ++k) pose.position[row] -= r[row][k]*v[12+k];
    auto& q = pose.orientation;
    const double trace = r[0][0]+r[1][1]+r[2][2];
    if (trace > 0) {
        const double s = 2*std::sqrt(trace+1);
        q[3] = .25*s; q[0] = (r[2][1]-r[1][2])/s; q[1] = (r[0][2]-r[2][0])/s; q[2] = (r[1][0]-r[0][1])/s;
    } else {
        unsigned i = r[1][1] > r[0][0] ? 1u : 0u;
        if (r[2][2] > r[i][i]) i = 2;
        const unsigned j = (i+1)%3, k = (i+2)%3;
        const double s = 2*std::sqrt(1+r[i][i]-r[j][j]-r[k][k]);
        q[i] = .25*s; q[j] = (r[i][j]+r[j][i])/s; q[k] = (r[i][k]+r[k][i])/s; q[3] = (r[k][j]-r[j][k])/s;
    }
    double norm = 0;
    for (double value : q) norm += value*value;
    if (!std::isfinite(norm) || norm <= 0) return TDVR_INVALID_ARGUMENT;
    for (double& value : q) value /= std::sqrt(norm);
    *output = pose; return TDVR_OK;
}

TdvrResult tdvr_prepare_engine_cameras(const TdvrStereoFrame& frame, TdvrEngineCameraPair* output) {
    if (!output || !frame.valid()) return TDVR_INVALID_ARGUMENT;
    TdvrEngineCameraPair result{};
    result.frame = frame.key();
    const TdvrEyeFrame* eyes[] = {&frame.left_eye(), &frame.right_eye()};
    for (int eye = 0; eye < 2; ++eye) {
        auto& target = result.eyes[eye];
        if (!convert(eyes[eye]->projection, target.projection) || !convert(eyes[eye]->view, target.view))
            return TDVR_INVALID_ARGUMENT;
        // RH finite-depth projection must remain nondegenerate in engine precision.
        // Rounding near/far separation away would break depth reconstruction.
        if (!(target.projection[0] > 0 && target.projection[5] > 0
            && target.projection[10] < -1 && target.projection[14] < 0
            && target.projection[11] == -1)) return TDVR_INVALID_ARGUMENT;
        // Reconstruct finite clip distances from the original DOUBLE projection,
        // not its rounded float coefficients. These are in scaled world units.
        const double a = eyes[eye]->projection.m[10], b = eyes[eye]->projection.m[11];
        const double near_clip = b/a, far_clip = b/(a+1);
        if (!std::isfinite(near_clip) || !std::isfinite(far_clip)
            || near_clip <= 0 || far_clip > std::numeric_limits<float>::max()) return TDVR_INVALID_ARGUMENT;
        target.near_clip = static_cast<float>(near_clip);
        target.far_clip = static_cast<float>(far_clip);
        if (!(target.near_clip > 0 && target.far_clip > target.near_clip)) return TDVR_INVALID_ARGUMENT;
    }
    *output = result;
    return TDVR_OK;
}

TdvrEngineCameraScope::TdvrEngineCameraScope(TdvrEngineCameraMatrices& camera,
    const TdvrEngineCameraMatrices& eye) noexcept : camera_(camera) {
    std::memcpy(&original_, &camera_, sizeof(camera_));
    std::memcpy(&camera_, &eye, sizeof(camera_));
}
TdvrEngineCameraScope::~TdvrEngineCameraScope() {
    std::memcpy(&camera_, &original_, sizeof(camera_));
}
