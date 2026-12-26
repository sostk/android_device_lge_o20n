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

#include "C2LgAvcDec.h"
#include "C2LgStore.h"

namespace android {

namespace {
constexpr size_t kMinInputBufferSize = 2 * 1024 * 1024;
// H.264 may change the order over 16 pictures, and the chip works on one or two more
constexpr uint32_t kDefaultOutputDelay = 18;
constexpr uint32_t kMaxOutputDelay = 34;
constexpr uint64_t kLost = 40;    // a picture that is so far behind the others does not come any more
}  // namespace

class C2LgAvcDec::IntfImpl : public SimpleInterface<void>::BaseParams {
public:
    explicit IntfImpl(const std::shared_ptr<C2ReflectorHelper> &helper)
        : SimpleInterface<void>::BaseParams(
                helper,
                kName,
                C2Component::KIND_DECODER,
                C2Component::DOMAIN_VIDEO,
                MEDIA_MIMETYPE_VIDEO_AVC) {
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

private:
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

C2LgAvcDec::C2LgAvcDec(c2_node_id_t id, const std::shared_ptr<IntfImpl>& intf)
    : SimpleC2Component(std::make_shared<SimpleInterface<IntfImpl>>(kName, id, intf)), mIntf(intf) {}

C2LgAvcDec::~C2LgAvcDec() { onRelease(); }

bool C2LgAvcDec::startDecoder() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mEnded = mFailed = mQuit = false;
        mEosIndex = kNone;
        mEosOut = {};
        mWaiting.clear();
    }
    mSendConfig = true;
    mSignalledEos = false;
    return mDecoder.open([this](const o20n::Picture& p) { onPicture(p); },
                         [this](bool failed) {
                             std::lock_guard<std::mutex> l(mLock);
                             mEnded = true;
                             mFailed |= failed;
                             mCond.notify_all();
                         });
}

void C2LgAvcDec::stopDecoder() {
    {
        std::lock_guard<std::mutex> l(mLock);
        mQuit = true;
    }
    mDecoder.close();    // waits for the decoder's thread, so without the lock
    std::lock_guard<std::mutex> l(mLock);
    mWaiting.clear();
    mPool.reset();
    mEosOut = {};
}

c2_status_t C2LgAvcDec::onInit() { return startDecoder() ? C2_OK : C2_NO_INIT; }

c2_status_t C2LgAvcDec::onStop() {
    stopDecoder();
    return C2_OK;
}

void C2LgAvcDec::onReset() {
    stopDecoder();
    mConfig.clear();
}

void C2LgAvcDec::onRelease() { stopDecoder(); }

// The decoder has no "forget everything", closing and opening it does the same. Android already took its jobs back
c2_status_t C2LgAvcDec::onFlush_sm() {
    stopDecoder();
    return startDecoder() ? C2_OK : C2_CORRUPTED;
}

// The job of a picture may still be on its way from process() into SimpleC2Component's list, finish() does nothing then.
// So again until it is there; when it never comes, Android took it back (flush).
void C2LgAvcDec::giveBack(uint64_t index, Out out) {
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

void C2LgAvcDec::giveBackEmpty(uint64_t olderThan) {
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

// in the decoder's thread
void C2LgAvcDec::onPicture(const o20n::Picture& p) {
    std::shared_ptr<C2BlockPool> pool;
    {
        std::lock_guard<std::mutex> l(mLock);
        if (mQuit || !mWaiting.count(p.index)) return;    // the second picture of one job, or one from before a flush
        pool = mPool;
    }
    if (!pool) return;
    if (p.damaged) ALOGW("picture %llu is damaged", (unsigned long long)p.index);

    Out out;
    std::shared_ptr<C2GraphicBlock> block;
    const uint32_t w = (p.width + 1) & ~1, h = (p.height + 1) & ~1;
    c2_status_t err = pool->fetchGraphicBlock((w + 15) & ~15, h, HAL_PIXEL_FORMAT_YV12,
                                              {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE}, &block);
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

    bool last;
    {
        std::lock_guard<std::mutex> l(mLock);
        if ((uint32_t)p.width != mWidth || (uint32_t)p.height != mHeight) {
            C2StreamPictureSizeInfo::output size(0u, p.width, p.height);
            std::vector<std::unique_ptr<C2SettingResult>> failures;
            if (mIntf->config({&size}, C2_MAY_BLOCK, &failures) == C2_OK) {
                mWidth = p.width; mHeight = p.height;
                out.size = C2Param::Copy(size);
            } else {
                ALOGE("cannot set the size %dx%d", p.width, p.height);
            }
        }
        mWaiting.erase(p.index);
        last = p.index == mEosIndex;
        if (last) mEosOut = std::move(out);
    }
    if (!last) giveBack(p.index, std::move(out));
    if (p.index > kLost) giveBackEmpty(p.index - kLost);
}

bool C2LgAvcDec::waitForEnd() {
    if (!mDecoder.sendEnd()) return false;
    std::unique_lock<std::mutex> l(mLock);
    if (!mCond.wait_for(l, std::chrono::seconds(3), [this] { return mEnded; })) ALOGW("the decoder did not finish");
    return !mFailed;
}

void C2LgAvcDec::process(const std::unique_ptr<C2Work>& work, const std::shared_ptr<C2BlockPool>& pool) {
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
        mPool = pool;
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
        if (!mSendConfig) mConfig.clear();    // new ones in the middle of the stream
        mConfig.insert(mConfig.end(), data, data + size);
        mSendConfig = true;
        size = 0;
    }

    if (size) {
        {
            std::lock_guard<std::mutex> l(mLock);
            mWaiting.insert(index);
            if (eos) mEosIndex = index;
        }
        bool ok;
        if (mSendConfig && !mConfig.empty()) {
            std::vector<uint8_t> both(mConfig);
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
c2_status_t C2LgAvcDec::drain(uint32_t drainMode, const std::shared_ptr<C2BlockPool>& pool) {
    if (drainMode == NO_DRAIN) return C2_OK;
    if (drainMode == DRAIN_CHAIN) return C2_OMITTED;
    {
        std::lock_guard<std::mutex> l(mLock);
        mPool = pool;
    }
    if (mSignalledEos) return C2_OK;
    const bool ok = waitForEnd();
    giveBackEmpty(kNone);
    stopDecoder();
    return startDecoder() && ok ? C2_OK : C2_CORRUPTED;
}

std::shared_ptr<C2Component> createLgAvcDec(const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id) {
    return std::make_shared<C2LgAvcDec>(id, std::make_shared<C2LgAvcDec::IntfImpl>(helper));
}

std::shared_ptr<C2ComponentInterface> createLgAvcDecInterface(const std::shared_ptr<C2ReflectorHelper>& helper, c2_node_id_t id) {
    return std::make_shared<SimpleInterface<C2LgAvcDec::IntfImpl>>(C2LgAvcDec::kName, id, std::make_shared<C2LgAvcDec::IntfImpl>(helper));
}

}  // namespace android
