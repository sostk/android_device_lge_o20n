//
// SPDX-License-Identifier: Apache-2.0
//
#pragma once

#include <memory>
#include <C2Component.h>
#include <util/C2InterfaceHelper.h>

#include "HwDecoder.h"

namespace android {
struct LgCodec { o20n::Codec codec; const char* name; const char* type; };
inline constexpr LgCodec kLgCodecs[] = {
    {o20n::Codec::AVC, "c2.lge.avc.decoder", "video/avc"},
    {o20n::Codec::HEVC, "c2.lge.hevc.decoder", "video/hevc"},
    {o20n::Codec::VP9, "c2.lge.vp9.decoder", "video/x-vnd.on2.vp9"},
    {o20n::Codec::AV1, "c2.lge.av1.decoder", "video/av01"},
    {o20n::Codec::MPEG2, "c2.lge.mpeg2.decoder", "video/mpeg2"},
    {o20n::Codec::MPEG4, "c2.lge.mpeg4.decoder", "video/mp4v-es"},
    {o20n::Codec::DOLBY, "c2.lge.dolby-vision.decoder", "video/dolby-vision"},
};
std::shared_ptr<C2Component> createLgVideoDec(o20n::Codec codec, const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id);
std::shared_ptr<C2ComponentInterface> createLgVideoDecInterface(o20n::Codec codec, const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id);
}
