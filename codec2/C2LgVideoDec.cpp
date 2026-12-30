/*
 * Copyright (C) 2017 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
// The settings (IntfImpl) are those of Android's own C2SoftAvcDec

#define LOG_TAG "o20n-codec2"
#include <log/log.h>

#include <chrono>
#include <thread>

#include <C2Debug.h>
#include <C2PlatformSupport.h>
#include <Codec2Mapper.h>
#include <SimpleC2Interface.h>
#include <libyuv.h>
#include <media/stagefright/foundation/MediaDefs.h>

#include "C2LgVideoDec.h"
#include "C2LgStore.h"
#include "../gralloc/video_ticket.h"

namespace android {

namespace {
const C2MemoryUsage kUsage = {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE};
constexpr size_t kMinInputBufferSize = 2 * 1024 * 1024;
// H.264 and HEVC may change the order over 16 pictures, and the chip works on one or two more
constexpr uint32_t kDefaultOutputDelay = 18;
constexpr uint32_t kMaxOutputDelay = 34;
const LgCodec& infoOf(o20n::Codec c) {
    for (const LgCodec& i : kLgCodecs) if (i.codec == c) return i;
    return kLgCodecs[0];
}
const char* nameOf(o20n::Codec c) { return infoOf(c).name; }
constexpr uint8_t kAv1Start[] = {0x12, 0};    // "temporal delimiter", files leave it out and the chip was only tested with it
constexpr uint64_t kLost = 40;    // a picture that is so far behind the others does not come any more
}  // namespace

class C2LgVideoDec::IntfImpl : public SimpleInterface<void>::BaseParams {
public:
    IntfImpl(o20n::Codec codec, const std::shared_ptr<C2ReflectorHelper> &helper)
        : SimpleInterface<void>::BaseParams(
                helper,
                nameOf(codec),
                C2Component::KIND_DECODER,
                C2Component::DOMAIN_VIDEO,
                infoOf(codec).type) {
        noPrivateBuffers(); // TODO: account for our buffers here
        noInputReferences();
        noOutputReferences();
        noInputLatency();
        noTimeStretch();

        // TODO: Proper support for reorder depth.
        addParameter(
                DefineParam(mActualOutputDelay, C2_PARAMKEY_OUTPUT_DELAY)
                .withDefault(new C2PortActualDelayTuning::output(kDefaultOutputDelay))
                .withFields({C2F(mActualOutputDelay, value).inRange(0, kMaxOutputDelay)})
                .withSetter(Setter<decltype(*mActualOutputDelay)>::StrictValueWithNoDeps)
                .build());

        // TODO: output latency and reordering

        addParameter(
                DefineParam(mAttrib, C2_PARAMKEY_COMPONENT_ATTRIBUTES)
                .withConstValue(new C2ComponentAttributesSetting(C2Component::ATTRIB_IS_TEMPORAL))
                .build());

        // coded and output picture size is the same for this codec
        addParameter(
                DefineParam(mSize, C2_PARAMKEY_PICTURE_SIZE)
                .withDefault(new C2StreamPictureSizeInfo::output(0u, 320, 240))
                .withFields({
                    C2F(mSize, width).inRange(2, 4096, 2),
                    C2F(mSize, height).inRange(2, 4096, 2),
                })
                .withSetter(SizeSetter)
                .build());

        addParameter(
                DefineParam(mMaxSize, C2_PARAMKEY_MAX_PICTURE_SIZE)
                .withDefault(new C2StreamMaxPictureSizeTuning::output(0u, 320, 240))
                .withFields({
                    C2F(mSize, width).inRange(2, 4096, 2),
                    C2F(mSize, height).inRange(2, 4096, 2),
                })
                .withSetter(MaxPictureSizeSetter, mSize)
                .build());

        if (codec == o20n::Codec::HEVC) {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_HEVC_MAIN, C2Config::LEVEL_HEVC_MAIN_5_1))
                    .withFields({
                        C2F(mProfileLevel, profile).oneOf({
                                C2Config::PROFILE_HEVC_MAIN,
                                C2Config::PROFILE_HEVC_MAIN_STILL,
                                C2Config::PROFILE_HEVC_MAIN_10}),    // comes out with 8 bit
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_HEVC_MAIN_1,
                                C2Config::LEVEL_HEVC_MAIN_2, C2Config::LEVEL_HEVC_MAIN_2_1,
                                C2Config::LEVEL_HEVC_MAIN_3, C2Config::LEVEL_HEVC_MAIN_3_1,
                                C2Config::LEVEL_HEVC_MAIN_4, C2Config::LEVEL_HEVC_MAIN_4_1,
                                C2Config::LEVEL_HEVC_MAIN_5, C2Config::LEVEL_HEVC_MAIN_5_1,
                                C2Config::LEVEL_HEVC_HIGH_4, C2Config::LEVEL_HEVC_HIGH_4_1,
                                C2Config::LEVEL_HEVC_HIGH_5, C2Config::LEVEL_HEVC_HIGH_5_1
                        })
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        } else if (codec == o20n::Codec::DOLBY) {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_DV_HE_08, C2Config::LEVEL_DV_MAIN_UHD_60))
                    .withFields({
                        C2F(mProfileLevel, profile).oneOf({    // one layer. 7 has two
                                C2Config::PROFILE_DV_HE_05, C2Config::PROFILE_DV_HE_08}),
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_DV_MAIN_HD_24, C2Config::LEVEL_DV_MAIN_HD_30,
                                C2Config::LEVEL_DV_MAIN_FHD_24, C2Config::LEVEL_DV_MAIN_FHD_30, C2Config::LEVEL_DV_MAIN_FHD_60,
                                C2Config::LEVEL_DV_MAIN_UHD_24, C2Config::LEVEL_DV_MAIN_UHD_30, C2Config::LEVEL_DV_MAIN_UHD_48,
                                C2Config::LEVEL_DV_MAIN_UHD_60})
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        } else if (codec == o20n::Codec::VP9) {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_VP9_0, C2Config::LEVEL_VP9_5_1))
                    .withFields({
                        // 10 bit is YouTube's HDR. Without HDR the software decoder takes it
                        o20n::DirectOut::hdrWanted() ? C2F(mProfileLevel, profile).oneOf({C2Config::PROFILE_VP9_0, C2Config::PROFILE_VP9_2})
                                                     : C2F(mProfileLevel, profile).oneOf({C2Config::PROFILE_VP9_0}),
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_VP9_1, C2Config::LEVEL_VP9_1_1,
                                C2Config::LEVEL_VP9_2, C2Config::LEVEL_VP9_2_1,
                                C2Config::LEVEL_VP9_3, C2Config::LEVEL_VP9_3_1,
                                C2Config::LEVEL_VP9_4, C2Config::LEVEL_VP9_4_1,
                                C2Config::LEVEL_VP9_5, C2Config::LEVEL_VP9_5_1
                        })
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        } else if (codec == o20n::Codec::AV1) {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_AV1_0, C2Config::LEVEL_AV1_5_1))
                    .withFields({
                        C2F(mProfileLevel, profile).equalTo(C2Config::PROFILE_AV1_0),
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_AV1_2, C2Config::LEVEL_AV1_2_1, C2Config::LEVEL_AV1_2_2, C2Config::LEVEL_AV1_2_3,
                                C2Config::LEVEL_AV1_3, C2Config::LEVEL_AV1_3_1, C2Config::LEVEL_AV1_3_2, C2Config::LEVEL_AV1_3_3,
                                C2Config::LEVEL_AV1_4, C2Config::LEVEL_AV1_4_1, C2Config::LEVEL_AV1_4_2, C2Config::LEVEL_AV1_4_3,
                                C2Config::LEVEL_AV1_5, C2Config::LEVEL_AV1_5_1
                        })
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        } else if (codec == o20n::Codec::MPEG2) {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_MP2V_MAIN, C2Config::LEVEL_MP2V_HIGH))
                    .withFields({
                        C2F(mProfileLevel, profile).oneOf({
                                C2Config::PROFILE_MP2V_SIMPLE, C2Config::PROFILE_MP2V_MAIN}),
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_MP2V_LOW, C2Config::LEVEL_MP2V_MAIN,
                                C2Config::LEVEL_MP2V_HIGH_1440, C2Config::LEVEL_MP2V_HIGH})
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        } else if (codec == o20n::Codec::MPEG4) {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_MP4V_ADVANCED_SIMPLE, C2Config::LEVEL_MP4V_5))
                    .withFields({
                        C2F(mProfileLevel, profile).oneOf({
                                C2Config::PROFILE_MP4V_SIMPLE, C2Config::PROFILE_MP4V_ADVANCED_SIMPLE}),
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_MP4V_0, C2Config::LEVEL_MP4V_0B, C2Config::LEVEL_MP4V_1,
                                C2Config::LEVEL_MP4V_2, C2Config::LEVEL_MP4V_3, C2Config::LEVEL_MP4V_3B,
                                C2Config::LEVEL_MP4V_4, C2Config::LEVEL_MP4V_4A, C2Config::LEVEL_MP4V_5,
                                C2Config::LEVEL_MP4V_6})
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        } else {
            addParameter(
                    DefineParam(mProfileLevel, C2_PARAMKEY_PROFILE_LEVEL)
                    .withDefault(new C2StreamProfileLevelInfo::input(0u,
                            C2Config::PROFILE_AVC_CONSTRAINED_BASELINE, C2Config::LEVEL_AVC_5_2))
                    .withFields({
                        C2F(mProfileLevel, profile).oneOf({
                                C2Config::PROFILE_AVC_CONSTRAINED_BASELINE,
                                C2Config::PROFILE_AVC_BASELINE,
                                C2Config::PROFILE_AVC_MAIN,
                                C2Config::PROFILE_AVC_CONSTRAINED_HIGH,
                                C2Config::PROFILE_AVC_PROGRESSIVE_HIGH,
                                C2Config::PROFILE_AVC_HIGH}),
                        C2F(mProfileLevel, level).oneOf({
                                C2Config::LEVEL_AVC_1, C2Config::LEVEL_AVC_1B, C2Config::LEVEL_AVC_1_1,
                                C2Config::LEVEL_AVC_1_2, C2Config::LEVEL_AVC_1_3,
                                C2Config::LEVEL_AVC_2, C2Config::LEVEL_AVC_2_1, C2Config::LEVEL_AVC_2_2,
                                C2Config::LEVEL_AVC_3, C2Config::LEVEL_AVC_3_1, C2Config::LEVEL_AVC_3_2,
                                C2Config::LEVEL_AVC_4, C2Config::LEVEL_AVC_4_1, C2Config::LEVEL_AVC_4_2,
                                C2Config::LEVEL_AVC_5, C2Config::LEVEL_AVC_5_1, C2Config::LEVEL_AVC_5_2
                        })
                    })
                    .withSetter(ProfileLevelSetter, mSize)
                    .build());
        }

        // how many pictures a second the player wants, with its speed (CatchUp.h)
        addParameter(
                DefineParam(mRate, C2_PARAMKEY_OPERATING_RATE)
                .withDefault(new C2OperatingRateTuning(0.f))
                .withFields({C2F(mRate, value).any()})
                .withSetter(Setter<decltype(*mRate)>::NonStrictValueWithNoDeps)
                .build());

        addParameter(
                DefineParam(mMaxInputSize, C2_PARAMKEY_INPUT_MAX_BUFFER_SIZE)
                .withDefault(new C2StreamMaxBufferSizeInfo::input(0u, kMinInputBufferSize))
                .withFields({
                    C2F(mMaxInputSize, value).any(),
                })
                .calculatedAs(MaxInputSizeSetter, mMaxSize)
                .build());

        C2ChromaOffsetStruct locations[1] = { C2ChromaOffsetStruct::ITU_YUV_420_0() };
        std::shared_ptr<C2StreamColorInfo::output> defaultColorInfo =
            C2StreamColorInfo::output::AllocShared(
                    1u, 0u, 8u /* bitDepth */, C2Color::YUV_420);
        memcpy(defaultColorInfo->m.locations, locations, sizeof(locations));

        defaultColorInfo =
            C2StreamColorInfo::output::AllocShared(
                    { C2ChromaOffsetStruct::ITU_YUV_420_0() },
                    0u, 8u /* bitDepth */, C2Color::YUV_420);
        helper->addStructDescriptors<C2ChromaOffsetStruct>();

        addParameter(
                DefineParam(mColorInfo, C2_PARAMKEY_CODED_COLOR_INFO)
                .withConstValue(defaultColorInfo)
                .build());

        addParameter(
                DefineParam(mDefaultColorAspects, C2_PARAMKEY_DEFAULT_COLOR_ASPECTS)
                .withDefault(new C2StreamColorAspectsTuning::output(
                        0u, C2Color::RANGE_UNSPECIFIED, C2Color::PRIMARIES_UNSPECIFIED,
                        C2Color::TRANSFER_UNSPECIFIED, C2Color::MATRIX_UNSPECIFIED))
                .withFields({
                    C2F(mDefaultColorAspects, range).inRange(
                                C2Color::RANGE_UNSPECIFIED,     C2Color::RANGE_OTHER),
                    C2F(mDefaultColorAspects, primaries).inRange(
                                C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
                    C2F(mDefaultColorAspects, transfer).inRange(
                                C2Color::TRANSFER_UNSPECIFIED,  C2Color::TRANSFER_OTHER),
                    C2F(mDefaultColorAspects, matrix).inRange(
                                C2Color::MATRIX_UNSPECIFIED,    C2Color::MATRIX_OTHER)
                })
                .withSetter(DefaultColorAspectsSetter)
                .build());

        // with this Android says that the decoder takes HDR10 films
        if ((codec == o20n::Codec::HEVC || codec == o20n::Codec::VP9) && o20n::DirectOut::hdrWanted()) {
            addParameter(
                    DefineParam(mHdrStaticInfo, C2_PARAMKEY_HDR_STATIC_INFO)
                    .withDefault(new C2StreamHdrStaticInfo::output(0u, C2HdrStaticMetadataStruct{}))
                    .withFields({
                        C2F(mHdrStaticInfo, mastering.red.x).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.red.y).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.green.x).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.green.y).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.blue.x).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.blue.y).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.white.x).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.white.y).inRange(0, 1),
                        C2F(mHdrStaticInfo, mastering.maxLuminance).inRange(0, 65535),
                        C2F(mHdrStaticInfo, mastering.minLuminance).inRange(0, 6.5535),
                        C2F(mHdrStaticInfo, maxCll).inRange(0, 65535),
                        C2F(mHdrStaticInfo, maxFall).inRange(0, 65535)
                    })
                    .withSetter(HdrStaticInfoSetter)
                    .build());
        }

        addParameter(
                DefineParam(mCodedColorAspects, C2_PARAMKEY_VUI_COLOR_ASPECTS)
                .withDefault(new C2StreamColorAspectsInfo::input(
                        0u, C2Color::RANGE_LIMITED, C2Color::PRIMARIES_UNSPECIFIED,
                        C2Color::TRANSFER_UNSPECIFIED, C2Color::MATRIX_UNSPECIFIED))
                .withFields({
                    C2F(mCodedColorAspects, range).inRange(
                                C2Color::RANGE_UNSPECIFIED,     C2Color::RANGE_OTHER),
                    C2F(mCodedColorAspects, primaries).inRange(
                                C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
                    C2F(mCodedColorAspects, transfer).inRange(
                                C2Color::TRANSFER_UNSPECIFIED,  C2Color::TRANSFER_OTHER),
                    C2F(mCodedColorAspects, matrix).inRange(
                                C2Color::MATRIX_UNSPECIFIED,    C2Color::MATRIX_OTHER)
                })
                .withSetter(CodedColorAspectsSetter)
                .build());

        addParameter(
                DefineParam(mColorAspects, C2_PARAMKEY_COLOR_ASPECTS)
                .withDefault(new C2StreamColorAspectsInfo::output(
                        0u, C2Color::RANGE_UNSPECIFIED, C2Color::PRIMARIES_UNSPECIFIED,
                        C2Color::TRANSFER_UNSPECIFIED, C2Color::MATRIX_UNSPECIFIED))
                .withFields({
                    C2F(mColorAspects, range).inRange(
                                C2Color::RANGE_UNSPECIFIED,     C2Color::RANGE_OTHER),
                    C2F(mColorAspects, primaries).inRange(
                                C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
                    C2F(mColorAspects, transfer).inRange(
                                C2Color::TRANSFER_UNSPECIFIED,  C2Color::TRANSFER_OTHER),
                    C2F(mColorAspects, matrix).inRange(
                                C2Color::MATRIX_UNSPECIFIED,    C2Color::MATRIX_OTHER)
                })
                .withSetter(ColorAspectsSetter, mDefaultColorAspects, mCodedColorAspects)
                .build());

        // TODO: support more formats?
        addParameter(
                DefineParam(mPixelFormat, C2_PARAMKEY_PIXEL_FORMAT)
                .withConstValue(new C2StreamPixelFormatInfo::output(
                                     0u, HAL_PIXEL_FORMAT_YCBCR_420_888))
                .build());
    }
    static C2R SizeSetter(bool mayBlock, const C2P<C2StreamPictureSizeInfo::output> &oldMe,
                          C2P<C2StreamPictureSizeInfo::output> &me) {
        (void)mayBlock;
        C2R res = C2R::Ok();
        if (!me.F(me.v.width).supportsAtAll(me.v.width)) {
            res = res.plus(C2SettingResultBuilder::BadValue(me.F(me.v.width)));
            me.set().width = oldMe.v.width;
        }
        if (!me.F(me.v.height).supportsAtAll(me.v.height)) {
            res = res.plus(C2SettingResultBuilder::BadValue(me.F(me.v.height)));
            me.set().height = oldMe.v.height;
        }
        return res;
    }

    static C2R MaxPictureSizeSetter(bool mayBlock, C2P<C2StreamMaxPictureSizeTuning::output> &me,
                                    const C2P<C2StreamPictureSizeInfo::output> &size) {
        (void)mayBlock;
        // TODO: get max width/height from the size's field helpers vs. hardcoding
        me.set().width = c2_min(c2_max(me.v.width, size.v.width), 4096u);
        me.set().height = c2_min(c2_max(me.v.height, size.v.height), 4096u);
        return C2R::Ok();
    }

    static C2R MaxInputSizeSetter(bool mayBlock, C2P<C2StreamMaxBufferSizeInfo::input> &me,
                                  const C2P<C2StreamMaxPictureSizeTuning::output> &maxSize) {
        (void)mayBlock;
        // assume compression ratio of 2
        me.set().value = c2_max((((maxSize.v.width + 15) / 16)
                * ((maxSize.v.height + 15) / 16) * 192), kMinInputBufferSize);
        return C2R::Ok();
    }

    static C2R ProfileLevelSetter(bool mayBlock, C2P<C2StreamProfileLevelInfo::input> &me,
                                  const C2P<C2StreamPictureSizeInfo::output> &size) {
        (void)mayBlock;
        (void)size;
        (void)me;  // TODO: validate
        return C2R::Ok();
    }

    static C2R DefaultColorAspectsSetter(bool mayBlock, C2P<C2StreamColorAspectsTuning::output> &me) {
        (void)mayBlock;
        if (me.v.range > C2Color::RANGE_OTHER) {
                me.set().range = C2Color::RANGE_OTHER;
        }
        if (me.v.primaries > C2Color::PRIMARIES_OTHER) {
                me.set().primaries = C2Color::PRIMARIES_OTHER;
        }
        if (me.v.transfer > C2Color::TRANSFER_OTHER) {
                me.set().transfer = C2Color::TRANSFER_OTHER;
        }
        if (me.v.matrix > C2Color::MATRIX_OTHER) {
                me.set().matrix = C2Color::MATRIX_OTHER;
        }
        return C2R::Ok();
    }

    static C2R CodedColorAspectsSetter(bool mayBlock, C2P<C2StreamColorAspectsInfo::input> &me) {
        (void)mayBlock;
        if (me.v.range > C2Color::RANGE_OTHER) {
                me.set().range = C2Color::RANGE_OTHER;
        }
        if (me.v.primaries > C2Color::PRIMARIES_OTHER) {
                me.set().primaries = C2Color::PRIMARIES_OTHER;
        }
        if (me.v.transfer > C2Color::TRANSFER_OTHER) {
                me.set().transfer = C2Color::TRANSFER_OTHER;
        }
        if (me.v.matrix > C2Color::MATRIX_OTHER) {
                me.set().matrix = C2Color::MATRIX_OTHER;
        }
        return C2R::Ok();
    }

    static C2R ColorAspectsSetter(bool mayBlock, C2P<C2StreamColorAspectsInfo::output> &me,
                                  const C2P<C2StreamColorAspectsTuning::output> &def,
                                  const C2P<C2StreamColorAspectsInfo::input> &coded) {
        (void)mayBlock;
        // take default values for all unspecified fields, and coded values for specified ones
        me.set().range = coded.v.range == RANGE_UNSPECIFIED ? def.v.range : coded.v.range;
        me.set().primaries = coded.v.primaries == PRIMARIES_UNSPECIFIED
                ? def.v.primaries : coded.v.primaries;
        me.set().transfer = coded.v.transfer == TRANSFER_UNSPECIFIED
                ? def.v.transfer : coded.v.transfer;
        me.set().matrix = coded.v.matrix == MATRIX_UNSPECIFIED ? def.v.matrix : coded.v.matrix;
        return C2R::Ok();
    }

    std::shared_ptr<C2StreamColorAspectsInfo::output> getColorAspects_l() {
        return mColorAspects;
    }

    float rate_l() const { return mRate->value; }

    // what the app or the file says, not every stream has it inside
    VideoColours fromFile_l() const {
        const int type = mDefaultColorAspects->transfer == TRANSFER_ST2084 ? 1 : mDefaultColorAspects->transfer == TRANSFER_HLG ? 2 : 0;
        if (!type) return o20n::kNormalColours;
        VideoColours c = {type, mDefaultColorAspects->primaries == PRIMARIES_BT709 ? 1 : 2, 0, 0};
        if (type == 1 && mHdrStaticInfo) {
            c.mastering = std::clamp(mHdrStaticInfo->mastering.maxLuminance, 0.f, 10000.f);
            c.content = std::clamp(mHdrStaticInfo->maxCll, 0.f, 10000.f);
        }
        return c;
    }

    static C2R HdrStaticInfoSetter(bool mayBlock, C2P<C2StreamHdrStaticInfo::output> &me) {
        (void)mayBlock;
        auto fit = [](float v, float most) { return v > 0 ? std::min(v, most) : 0.f; };    // not a number: 0
        auto& s = me.set();
        for (auto* p : {&s.mastering.red, &s.mastering.green, &s.mastering.blue, &s.mastering.white}) {
            p->x = fit(p->x, 1); p->y = fit(p->y, 1);
        }
        s.mastering.maxLuminance = fit(s.mastering.maxLuminance, 65535);
        s.mastering.minLuminance = fit(s.mastering.minLuminance, 6.5535f);
        s.maxCll = fit(s.maxCll, 65535);
        s.maxFall = fit(s.maxFall, 65535);
        return C2R::Ok();
    }

private:
    std::shared_ptr<C2StreamHdrStaticInfo::output> mHdrStaticInfo;    // only when the TV shows HDR
    std::shared_ptr<C2OperatingRateTuning> mRate;
    std::shared_ptr<C2StreamProfileLevelInfo::input> mProfileLevel;
    std::shared_ptr<C2StreamPictureSizeInfo::output> mSize;
    std::shared_ptr<C2StreamMaxPictureSizeTuning::output> mMaxSize;
    std::shared_ptr<C2StreamMaxBufferSizeInfo::input> mMaxInputSize;
    std::shared_ptr<C2StreamColorInfo::output> mColorInfo;
    std::shared_ptr<C2StreamColorAspectsInfo::input> mCodedColorAspects;
    std::shared_ptr<C2StreamColorAspectsTuning::output> mDefaultColorAspects;
    std::shared_ptr<C2StreamColorAspectsInfo::output> mColorAspects;
    std::shared_ptr<C2StreamPixelFormatInfo::output> mPixelFormat;
};

C2LgVideoDec::C2LgVideoDec(o20n::Codec codec, c2_node_id_t id, const std::shared_ptr<IntfImpl>& intf)
    : SimpleC2Component(std::make_shared<SimpleInterface<IntfImpl>>(nameOf(codec), id, intf)), mCodec(codec), mIntf(intf) {}

C2LgVideoDec::~C2LgVideoDec() { onRelease(); }

bool C2LgVideoDec::startDecoder() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mEnded = mFailed = mQuit = false;
        mEosIndex = kNone;
        mEosOut = {};
        mWaiting.clear();
        mTimes.clear();
        mCatchUp.start();
        mLeftOut = 0;
        mBlocks.clear();
    }
    mSendConfig = true;
    mSignalledEos = false;
    mColours = o20n::kNormalColours;    // the decoder's thread is not running
    mBlock.clear();
    if (mDirect) {
        mCopyOnly = false;
        mDirectOut.start([this](const decoded_buffer_t& f) { mDecoder.giveBack(f); }, [this] {
            std::shared_ptr<C2BlockPool> pool;
            std::shared_ptr<C2GraphicBlock> block;
            uint32_t w, h;
            {
                std::lock_guard<std::mutex> l(mLock);
                if (!mQuit) pool = mPool;
                w = mTicketWidth; h = mTicketHeight;
            }
            if (pool) pool->fetchGraphicBlock(w, h, HAL_PIXEL_FORMAT_YV12, kUsage, &block);
            return block;
        }, mCodec == o20n::Codec::DOLBY);
    }
    return mDecoder.open(mCodec, [this](const o20n::Picture& p) { onPicture(p); },
                         [this](bool failed) {
                             std::lock_guard<std::mutex> l(mLock);
                             mEnded = true;
                             mFailed |= failed;
                             mCond.notify_all();
                         },
                         mDirect ? o20n::HwDecoder::OnRaw([this](uint64_t i, const decoded_buffer_t& f) { return onRaw(i, f); }) : nullptr,
                         [this](uint64_t i) { return leaveOut(i); });
}

void C2LgVideoDec::stopDecoder() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mQuit = true;
    }
    if (mDirect) mDirectOut.stop();    // needs the open decoder
    mDecoder.close();    // waits for the decoder's thread, so without the lock
    std::lock_guard<std::mutex> l(mLock);
    mWaiting.clear();
    mPool.reset();
    mEosOut = {};
}

c2_status_t C2LgVideoDec::onInit() { return startDecoder() ? C2_OK : C2_NO_INIT; }

c2_status_t C2LgVideoDec::onStop() {
    stopDecoder();
    return C2_OK;
}

void C2LgVideoDec::onReset() {
    stopDecoder();
    mConfig.clear();
}

void C2LgVideoDec::onRelease() { stopDecoder(); }

// The decoder has no "forget everything", closing and opening it does the same. Android already took its jobs back
c2_status_t C2LgVideoDec::onFlush_sm() {
    stopDecoder();
    return startDecoder() ? C2_OK : C2_CORRUPTED;
}

// The job of a picture may still be on its way from process() into SimpleC2Component's list, finish() does nothing then.
// So again until it is there; when it never comes, Android took it back (flush).
void C2LgVideoDec::giveBack(uint64_t index, Out out) {
    for (int i = 0; i < 200; i++) {
        bool done = false;
        finish(index, [&](const std::unique_ptr<C2Work>& work) {
            auto& output = work->worklets.front()->output;
            output.flags = (C2FrameData::flags_t)0;
            output.buffers.clear();
            if (out.size) output.configUpdate.push_back(std::move(out.size));
            if (out.buffer) output.buffers.push_back(out.buffer);
            output.ordinal = work->input.ordinal;
            work->workletsProcessed = 1u;
            work->result = C2_OK;
            done = true;
        });
        if (done) return;
        {
            std::lock_guard<std::mutex> l(mLock);
            if (mQuit) return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ALOGW("nobody waits for picture %llu", (unsigned long long)index);
}

static int64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void C2LgVideoDec::giveBackEmpty(uint64_t olderThan) {
    std::vector<uint64_t> lost;
    {
        std::lock_guard<std::mutex> l(mLock);
        for (auto i = mWaiting.begin(); i != mWaiting.end() && *i < olderThan;) {
            if (*i == mEosIndex) { ++i; continue; }
            lost.push_back(*i);
            i = mWaiting.erase(i);
        }
    }
    for (uint64_t i : lost) giveBack(i, {});
}

// SimpleC2Component's pool waits for a free buffer for ever. While a video is paused there is none, and a seek has to stop our threads
// then. So take the pool behind it. With mLock
void C2LgVideoDec::setPool(const std::shared_ptr<C2BlockPool>& pool) {
    if (mPool && mPool->getLocalId() == pool->getLocalId()) return;
    if (GetCodec2BlockPool(pool->getLocalId(), shared_from_this(), &mPool) != C2_OK || !mPool) mPool = pool;
}

c2_status_t C2LgVideoDec::fetch(C2BlockPool& pool, uint32_t w, uint32_t h, std::shared_ptr<C2GraphicBlock>* block, bool* waited) {
    while (true) {
        const c2_status_t err = pool.fetchGraphicBlock(w, h, HAL_PIXEL_FORMAT_YV12, kUsage, block);
        if (err != C2_BLOCKING) return err;    // that one took 10 ms
        if (waited) *waited = true;
        std::lock_guard<std::mutex> l(mLock);
        if (mQuit) return C2_CANCELED;
    }
}

// Android has to know when the stream is HDR, else it draws it too pale. What normal streams say was never needed.
// In the decoder's thread
void C2LgVideoDec::setColours(const decoded_buffer_t::decoded_buffer_hdr& hdr, bool dolby) {
    IntfImpl::Lock lock = mIntf->lock();
    const VideoColours old = mColours;
    // a VP9 stream has no word for HDR10 or HLG, whatever the decoder puts there. The app says it
    mColours = mCodec == o20n::Codec::VP9 ? mIntf->fromFile_l() : o20n::coloursOf(hdr, old.type ? old : mIntf->fromFile_l());
    if (dolby) mColours = {3, 2, 0, 0};    // for Android it's like HDR10, it doesn't draw the picture itself
    if (mColours.type == old.type && mColours.primaries == old.primaries) return;
    lock.unlock();
    C2StreamColorAspectsInfo::input coded(0u, RANGE_LIMITED, PRIMARIES_UNSPECIFIED, TRANSFER_UNSPECIFIED, MATRIX_UNSPECIFIED);
    if (mColours.type) {
        coded.range = hdr.video_full_range_flag == 1 ? RANGE_FULL : RANGE_LIMITED;
        coded.primaries = mColours.primaries == 2 ? PRIMARIES_BT2020 : mColours.primaries ? PRIMARIES_BT709 : PRIMARIES_BT601_625;
        coded.transfer = mColours.type == 2 ? TRANSFER_HLG : TRANSFER_ST2084;
        coded.matrix = mColours.primaries == 2 ? MATRIX_BT2020 : mColours.primaries ? MATRIX_BT709 : MATRIX_BT601;
    }
    std::vector<std::unique_ptr<C2SettingResult>> failures;
    if (mIntf->config({&coded}, C2_MAY_BLOCK, &failures) != C2_OK) ALOGE("cannot set the colours");
    ALOGI("the stream is %s, made for %d cd/m2, brightest %d", mColours.type == 3 ? "Dolby Vision" : mColours.type == 1 ? "HDR10" : mColours.type ? "HLG" : "not HDR", mColours.mastering, mColours.content);
}

// in the decoder's thread
void C2LgVideoDec::onPicture(const o20n::Picture& p) {
    std::shared_ptr<C2BlockPool> pool;
    {
        std::lock_guard<std::mutex> l(mLock);
        if (mQuit || !mWaiting.count(p.index)) return;    // the second picture of one job, or one from before a flush
        pool = mPool;
    }
    if (!pool) return;
    if (!p.y) {    // lost on the way, the job goes back empty
        giveBackEmpty(p.index + 1);
        return;
    }
    if (p.damaged) ALOGW("picture %llu is damaged", (unsigned long long)p.index);
    setColours(p.hdr);

    Out out;
    std::shared_ptr<C2GraphicBlock> block;
    const uint32_t w = (p.width + 1) & ~1, h = (p.height + 1) & ~1;
    bool waited = false;
    c2_status_t err = fetch(*pool, (w + 15) & ~15, h, &block, &waited);
    if (err == C2_CANCELED) return;
    if (err == C2_OK) {
        C2GraphicView view = block->map().get();
        const C2PlanarLayout layout = view.layout();
        if (view.error() == C2_OK && layout.numPlanes >= 3 && layout.planes[1].colInc == 1) {
            libyuv::NV12ToI420(p.y, p.stride, p.uv, p.stride,
                               view.data()[C2PlanarLayout::PLANE_Y], layout.planes[C2PlanarLayout::PLANE_Y].rowInc,
                               view.data()[C2PlanarLayout::PLANE_U], layout.planes[C2PlanarLayout::PLANE_U].rowInc,
                               view.data()[C2PlanarLayout::PLANE_V], layout.planes[C2PlanarLayout::PLANE_V].rowInc,
                               p.width, p.height);
        } else {
            err = C2_CORRUPTED;
        }
    }
    if (err == C2_OK) {
        out.buffer = createGraphicBuffer(block, C2Rect(p.width, p.height));
        IntfImpl::Lock lock = mIntf->lock();
        out.buffer->setInfo(mIntf->getColorAspects_l());
    } else {
        ALOGE("no buffer for a %dx%d picture: %d", p.width, p.height, err);
    }
    {
        std::lock_guard<std::mutex> l(mLock);
        if (auto t = mTimes.find(p.index); t != mTimes.end()) mCatchUp.out(t->second, nowUs(), waited);
    }
    done(p.index, std::move(out), p.width, p.height);
}

// The video is behind, or played faster than the scaler can work, and this one would only cost time. Its job goes back empty.
// In the decoder's thread
bool C2LgVideoDec::leaveOut(uint64_t index) {
    IntfImpl::Lock lock = mIntf->lock();
    const float rate = mIntf->rate_l();
    lock.unlock();
    {
        std::lock_guard<std::mutex> l(mLock);
        if (rate != mRate && rate >= 0) {
            mRate = rate;
            ALOGI("the player wants %.2f pictures a second", rate);
        }
        mCatchUp.rate(mRate);
        auto t = mTimes.find(index);
        if (mQuit || t == mTimes.end() || !mWaiting.count(index) || index == mEosIndex || !mCatchUp.leaveOut(t->second)) return false;
        mTimes.erase(t);
        mWaiting.erase(index);
        ++mGivingBack;
        if (mLeftOut++ % 60 == 0) ALOGI("the video is behind or too fast, leaving out pictures (%u until now)", mLeftOut);
    }
    giveBack(index, {});
    std::lock_guard<std::mutex> l(mLock);
    --mGivingBack;
    mCond.notify_all();
    return true;
}

// The numbers of this picture, in mBlock. Without some the last ones stay, false: there were none yet. In the decoder's thread
bool C2LgVideoDec::takeDolby(uint64_t index) {
    if (mCodec != o20n::Codec::DOLBY) return false;
    std::lock_guard<std::mutex> l(mLock);
    if (auto i = mBlocks.find(index); i != mBlocks.end()) {
        mBlock = std::move(i->second);
        mBlocks.erase(i);
    }
    return !mBlock.empty();
}

// in the decoder's thread: straight to the screen, if the app gave us a surface for that
bool C2LgVideoDec::onRaw(uint64_t index, const decoded_buffer_t& f) {
    std::shared_ptr<C2BlockPool> pool;
    {
        std::lock_guard<std::mutex> l(mLock);
        if (!mQuit && mWaiting.count(index)) pool = mPool;
    }
    if (!pool) {    // like in onPicture()
        mDecoder.giveBack(f);
        return true;
    }
    if (mCopyOnly) return false;
    const bool dolby = takeDolby(index);
    setColours(f.hdr, dolby);
    if (mColours.type && !o20n::DirectOut::hdrWanted()) {    // Android makes a normal picture of it
        mCopyOnly = true;
        return false;
    }
    const int w = f.width - f.crop_left - f.crop_right, h = f.height - f.crop_top - f.crop_bottom;
    if (w < 64 || h < 64) return false;
    const uint32_t bw = ticketPicture(w, w), bh = ticketPicture(h, w);
    std::shared_ptr<C2GraphicBlock> block;
    {
        std::lock_guard<std::mutex> l(mLock);
        mTicketWidth = (bw + 15) & ~15; mTicketHeight = bh;
    }
    if (const c2_status_t err = fetch(*pool, (bw + 15) & ~15, bh, &block); err != C2_OK) {
        mDecoder.giveBack(f);
        if (err != C2_CANCELED) {
            ALOGE("no small buffer for a %dx%d picture: %d", w, h, err);
            giveBackEmpty(index + 1);
        }
        return true;
    }
    if (!o20n::DirectOut::canShow(block)) {    // and do not try it with every picture: another size every time is slow
        ALOGI("this surface needs copies");
        mCopyOnly = true;
        return false;
    }
    if (!mDirectOut.put(block, f, mColours, dolby ? &mBlock : nullptr)) return false;
    if (f.error_blocks) ALOGW("picture %llu is damaged", (unsigned long long)index);
    Out out;
    out.buffer = createGraphicBuffer(block, C2Rect(bw, bh));
    {
        IntfImpl::Lock lock = mIntf->lock();
        out.buffer->setInfo(mIntf->getColorAspects_l());
    }
    done(index, std::move(out), w, h);
    return true;
}

void C2LgVideoDec::done(uint64_t index, Out out, int width, int height) {
    bool last;
    {
        std::lock_guard<std::mutex> l(mLock);
        if ((uint32_t)width != mWidth || (uint32_t)height != mHeight) {
            C2StreamPictureSizeInfo::output size(0u, width, height);
            std::vector<std::unique_ptr<C2SettingResult>> failures;
            if (mIntf->config({&size}, C2_MAY_BLOCK, &failures) == C2_OK) {
                mWidth = width; mHeight = height;
                out.size = C2Param::Copy(size);
            } else {
                ALOGE("cannot set the size %dx%d", width, height);
            }
        }
        mWaiting.erase(index);
        last = index == mEosIndex;
        if (last) mEosOut = std::move(out);
        ++mGivingBack;
    }
    if (inOrder()) giveBackEmpty(index);    // had only pictures that are not shown
    if (!last) giveBack(index, std::move(out));
    if (!inOrder() && index > kLost) giveBackEmpty(index - kLost);
    std::lock_guard<std::mutex> l(mLock);
    --mGivingBack;
    mCond.notify_all();
}

bool C2LgVideoDec::waitForEnd() {
    if (!mDecoder.sendEnd()) return false;
    std::unique_lock<std::mutex> l(mLock);
    if (!mCond.wait_for(l, std::chrono::seconds(3), [this] { return mEnded; })) ALOGW("the decoder did not finish");
    // VP9 comes to its end before its last picture
    if (inOrder() && !mFailed) mCond.wait_for(l, std::chrono::milliseconds(500), [this] { return (mWaiting.empty() && !mGivingBack) || mFailed || mQuit; });
    return !mFailed;
}

void C2LgVideoDec::process(const std::unique_ptr<C2Work>& work, const std::shared_ptr<C2BlockPool>& pool) {
    auto& output = work->worklets.front()->output;
    work->result = C2_OK;
    work->workletsProcessed = 0u;
    output.flags = work->input.flags;
    output.buffers.clear();
    output.ordinal = work->input.ordinal;

    const bool eos = work->input.flags & C2FrameData::FLAG_END_OF_STREAM;
    const uint64_t index = work->input.ordinal.frameIndex.peeku();
    auto finishNow = [&](c2_status_t result) {
        work->result = result;
        work->workletsProcessed = 1u;
        work->input.buffers.clear();
    };

    bool failed;
    {
        std::lock_guard<std::mutex> l(mLock);
        setPool(pool);
        failed = mFailed;
    }
    if (failed || mSignalledEos || !mDecoder.isOpen()) { finishNow(failed ? C2_CORRUPTED : C2_BAD_VALUE); return; }

    const uint8_t* data = nullptr;
    size_t size = 0;
    C2ReadView view = mDummyReadView;
    if (!work->input.buffers.empty()) {
        view = work->input.buffers[0]->data().linearBlocks().front().map().get();
        if (view.error()) { finishNow(view.error()); return; }
        data = view.data();
        size = view.capacity();
    }

    if (size && (work->input.flags & C2FrameData::FLAG_CODEC_CONFIG)) {
        // Dolby Vision: a file also has a description for the player, without start code
        if (!inOrder() && (mCodec != o20n::Codec::DOLBY || o20n::hasStartCode(data, size))) {    // VP9 and AV1: only a description of the file, the stream has all that the chip needs
            if (!mSendConfig) mConfig.clear();    // new ones in the middle of the stream
            mConfig.insert(mConfig.end(), data, data + size);
            mSendConfig = true;
        }
        size = 0;
    }

    std::vector<uint8_t> video, block;
    if (size && mCodec == o20n::Codec::DOLBY) {
        o20n::splitDolby(data, size, &video, &block);
        data = video.data();
        size = video.size();    // 0: no picture in it, only numbers
    }
    if (size) {
        {
            std::lock_guard<std::mutex> l(mLock);
            if (mWaiting.empty()) mCatchUp.idle();
            mWaiting.insert(index);
            mTimes[index] = work->input.ordinal.timestamp.peekll();
            while (mTimes.size() > 256) mTimes.erase(mTimes.begin());    // jobs without a picture
            if (eos) mEosIndex = index;
            if (o20n::dolbyProfile(block)) mBlocks[index] = std::move(block);
            // of lost pictures, and nobody takes them when the app draws the pictures itself
            while (mBlocks.size() > 2 * kLost) mBlocks.erase(mBlocks.begin());
        }
        bool ok;
        std::vector<uint8_t> both;
        if (mSendConfig) both = mConfig;
        if (mCodec == o20n::Codec::AV1 && ((data[0] >> 3) & 15) != 2) both.assign(std::begin(kAv1Start), std::end(kAv1Start));
        if (!both.empty()) {
            both.insert(both.end(), data, data + size);
            ok = mDecoder.feed(both.data(), both.size(), index);
        } else {
            ok = mDecoder.feed(data, size, index);
        }
        mSendConfig = false;
        if (!ok) {
            std::lock_guard<std::mutex> l(mLock);
            mWaiting.erase(index);
            finishNow(C2_CORRUPTED);
            return;
        }
    }

    if (eos) {
        const bool ok = waitForEnd();
        mSignalledEos = true;
        giveBackEmpty(kNone);
        std::lock_guard<std::mutex> l(mLock);
        if (mEosOut.size) output.configUpdate.push_back(std::move(mEosOut.size));
        if (mEosOut.buffer) output.buffers.push_back(std::move(mEosOut.buffer));
        mEosOut = {};
        finishNow(ok ? C2_OK : C2_CORRUPTED);
    } else if (!size) {
        output.flags = (C2FrameData::flags_t)0;
        finishNow(C2_OK);
    }
    // otherwise onPicture() finishes this job
}

// everything out, but the stream may go on afterwards
c2_status_t C2LgVideoDec::drain(uint32_t drainMode, const std::shared_ptr<C2BlockPool>& pool) {
    if (drainMode == NO_DRAIN) return C2_OK;
    if (drainMode == DRAIN_CHAIN) return C2_OMITTED;
    {
        std::lock_guard<std::mutex> l(mLock);
        setPool(pool);
    }
    if (mSignalledEos) return C2_OK;
    const bool ok = waitForEnd();
    giveBackEmpty(kNone);
    stopDecoder();
    return startDecoder() && ok ? C2_OK : C2_CORRUPTED;
}

std::shared_ptr<C2Component> createLgVideoDec(o20n::Codec codec, const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id) {
    return std::make_shared<C2LgVideoDec>(codec, id, std::make_shared<C2LgVideoDec::IntfImpl>(codec, helper));
}

std::shared_ptr<C2ComponentInterface> createLgVideoDecInterface(o20n::Codec codec, const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id) {
    return std::make_shared<SimpleInterface<C2LgVideoDec::IntfImpl>>(nameOf(codec), id, std::make_shared<C2LgVideoDec::IntfImpl>(codec, helper));
}

}  // namespace android
