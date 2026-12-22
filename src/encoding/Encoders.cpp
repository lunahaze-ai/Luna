#include "encoding/Encoders.h"

#include <mferror.h>
#include <wmcodecdsp.h>
#include <propsys.h>
#include <propvarutil.h>

namespace luna {
namespace {

// Seeking lands on key frames; a longer interval saves space on static screens.
constexpr LONG kKeyFrameIntervalMs = 60'000;
// Lowest setting at which small text stays clean (see docs/ENCODING.md).
constexpr LONG kQuality = 85;
// During lasting motion: a third of the size, and text can still be read.
constexpr LONG kSoftQuality = 40;
// Fastest search: 40 % less CPU for 2-6 % larger files.
constexpr LONG kComplexity = 0;
// FORMAT_VideoInfo from uuids.h, repeated to avoid pulling in DirectShow.
constexpr GUID kFormatVideoInfo = {0x05589f80, 0xc356, 0x11ce, {0xbf, 0x01, 0x00, 0xaa, 0x00, 0x55, 0x59, 0x5a}};

// "MP3 Encoder ACM Wrapper MFT", part of Windows 10 and 11.
constexpr GUID kMp3Encoder = {0x11103421, 0x354c, 0x4cca, {0xa7, 0xa3, 0x1a, 0xff, 0x9a, 0x5b, 0x67, 0x01}};

constexpr DWORD kUnknownOutputSize = 32 * 1024;  // 100 ms of MP3 is at most about 2 KB

HRESULT setProperty(IPropertyStore* store, const PROPERTYKEY& key, LONG value) {
    PROPVARIANT v;
    PropVariantInit(&v);
    v.vt = VT_I4;
    v.lVal = value;
    return store->SetValue(key, v);
}

HRESULT setFlag(IPropertyStore* store, const PROPERTYKEY& key, bool value) {
    PROPVARIANT v;
    PropVariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    return store->SetValue(key, v);
}

}  // namespace

HRESULT MftEncoder::begin() {
    MFT_OUTPUT_STREAM_INFO info{};
    LUNA_CHECK(mft_->GetOutputStreamInfo(0, &info));
    if (!(info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES)) {
        // The MP3 encoder reports no size, and says nothing when a buffer is too small.
        LUNA_CHECK(MFCreateMemoryBuffer(info.cbSize ? info.cbSize : kUnknownOutputSize, &scratchBuffer_));
        LUNA_CHECK(MFCreateSample(&scratch_));
        LUNA_CHECK(scratch_->AddBuffer(scratchBuffer_.Get()));
    }
    return mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
}

HRESULT MftEncoder::submit(IMFSample* sample) { return mft_->ProcessInput(0, sample, 0); }

HRESULT MftEncoder::next(IMFSample** packet) {
    *packet = nullptr;
    for (;;) {
        if (scratchBuffer_) scratchBuffer_->SetCurrentLength(0);
        if (scratch_) scratch_->DeleteAllItems();
        MFT_OUTPUT_DATA_BUFFER out{};
        out.pSample = scratch_.Get();
        DWORD status = 0;
        const HRESULT hr = mft_->ProcessOutput(0, 1, &out, &status);
        if (out.pEvents) out.pEvents->Release();
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return S_FALSE;
        LUNA_CHECK(hr);
        if (!scratch_) {
            *packet = out.pSample;
            if (*packet) return S_OK;
            continue;
        }
        DWORD length = 0;
        LUNA_CHECK(scratchBuffer_->GetCurrentLength(&length));
        if (length == 0) return S_FALSE;

        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> copy;
        LUNA_CHECK(MFCreateMemoryBuffer(length, &buffer));
        BYTE* dst = nullptr;
        BYTE* src = nullptr;
        LUNA_CHECK(buffer->Lock(&dst, nullptr, nullptr));
        LUNA_CHECK(scratchBuffer_->Lock(&src, nullptr, nullptr));
        memcpy(dst, src, length);
        scratchBuffer_->Unlock();
        buffer->Unlock();
        buffer->SetCurrentLength(length);
        LUNA_CHECK(MFCreateSample(&copy));
        LUNA_CHECK(copy->AddBuffer(buffer.Get()));
        LONGLONG time = 0;
        LONGLONG duration = 0;
        UINT32 clean = 0;
        if (SUCCEEDED(scratch_->GetSampleTime(&time))) copy->SetSampleTime(time);
        if (SUCCEEDED(scratch_->GetSampleDuration(&duration))) copy->SetSampleDuration(duration);
        if (SUCCEEDED(scratch_->GetUINT32(MFSampleExtension_CleanPoint, &clean)))
            copy->SetUINT32(MFSampleExtension_CleanPoint, clean);
        *packet = copy.Detach();
        return S_OK;
    }
}

HRESULT MftEncoder::drain() {
    LUNA_CHECK(mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0));
    return mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
}

HRESULT VideoEncoder::open(const VideoFormat& format, bool soft) {
    const VideoFormat f = format_ = format;
    LUNA_CHECK(CoCreateInstance(__uuidof(CWMVXEncMediaObject), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&mft_)));

    // Constant quality: BitrateGovernor controls size by spacing frames out.
    ComPtr<IPropertyStore> props;
    LUNA_CHECK(mft_.As(&props));
    LUNA_CHECK(setFlag(props.Get(), MFPKEY_VBRENABLED, true));
    LUNA_CHECK(setProperty(props.Get(), MFPKEY_VBRQUALITY, soft ? kSoftQuality : kQuality));
    LUNA_CHECK(setProperty(props.Get(), MFPKEY_COMPLEXITYEX, kComplexity));
    LUNA_CHECK(setProperty(props.Get(), MFPKEY_KEYDIST, kKeyFrameIntervalMs));

    ComPtr<IMFMediaType> input;
    LUNA_CHECK(MFCreateMediaType(&input));
    LUNA_CHECK(input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    LUNA_CHECK(input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_I420));
    LUNA_CHECK(input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    LUNA_CHECK(MFSetAttributeSize(input.Get(), MF_MT_FRAME_SIZE, f.width, f.height));
    LUNA_CHECK(MFSetAttributeRatio(input.Get(), MF_MT_FRAME_RATE, f.fps, 1));
    LUNA_CHECK(MFSetAttributeRatio(input.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    LUNA_CHECK(input->SetUINT32(MF_MT_DEFAULT_STRIDE, f.width));
    LUNA_CHECK(mft_->SetInputType(0, input.Get(), 0));

    LUNA_CHECK(MFCreateMediaType(&outputType_));
    LUNA_CHECK(outputType_->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    LUNA_CHECK(outputType_->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_WMV1));
    LUNA_CHECK(outputType_->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    LUNA_CHECK(outputType_->SetUINT32(MF_MT_AVG_BITRATE, f.bitrate));
    LUNA_CHECK(MFSetAttributeSize(outputType_.Get(), MF_MT_FRAME_SIZE, f.width, f.height));
    LUNA_CHECK(MFSetAttributeRatio(outputType_.Get(), MF_MT_FRAME_RATE, f.fps, 1));
    LUNA_CHECK(MFSetAttributeRatio(outputType_.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));

    // The ASF header must carry the decoder's private data.
    ComPtr<IWMCodecPrivateData> priv;
    LUNA_CHECK(mft_.As(&priv));
    DMO_MEDIA_TYPE partial{};
    LUNA_CHECK(MFInitAMMediaTypeFromMFMediaType(outputType_.Get(), kFormatVideoInfo,
                                                reinterpret_cast<AM_MEDIA_TYPE*>(&partial)));
    HRESULT hr = priv->SetPartialOutputType(&partial);
    CoTaskMemFree(partial.pbFormat);
    LUNA_CHECK(hr);
    ULONG size = 0;
    LUNA_CHECK(priv->GetPrivateData(nullptr, &size));
    if (size) {
        std::unique_ptr<BYTE[]> data(new BYTE[size]);
        LUNA_CHECK(priv->GetPrivateData(data.get(), &size));
        LUNA_CHECK(outputType_->SetBlob(MF_MT_USER_DATA, data.get(), size));
    }
    LUNA_CHECK(mft_->SetOutputType(0, outputType_.Get(), 0));
    return begin();
}

HRESULT VideoEncoder::requestKeyFrame() {
    ComPtr<IWMVideoForceKeyFrame> force;
    LUNA_CHECK(mft_.As(&force));
    return force->SetKeyFrame();
}

HRESULT AudioEncoder::open(UINT32 bitrate, Format format) {
    const bool mp3 = format == Format::Mp3;
    LUNA_CHECK(CoCreateInstance(mp3 ? kMp3Encoder : __uuidof(CWMAEncMediaObject), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&mft_)));

    ComPtr<IMFMediaType> input;
    LUNA_CHECK(MFCreateMediaType(&input));
    LUNA_CHECK(input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio));
    LUNA_CHECK(input->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM));
    LUNA_CHECK(input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 1));
    LUNA_CHECK(input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSampleRate));
    LUNA_CHECK(input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
    LUNA_CHECK(input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2));
    LUNA_CHECK(input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSampleRate * 2));
    LUNA_CHECK(input->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
    // The MP3 encoder wants its output type first, the WMA encoder its input type.
    if (!mp3) LUNA_CHECK(mft_->SetInputType(0, input.Get(), 0));

    // Pick the mode closest to the request among those this codec offers.
    UINT32 best = UINT32_MAX;
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(mft_->GetOutputAvailableType(0, i, &type))) break;
        GUID subtype{};
        UINT32 channels = 0;
        UINT32 rate = 0;
        UINT32 bytes = 0;
        type->GetGUID(MF_MT_SUBTYPE, &subtype);
        type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
        type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        type->GetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, &bytes);
        if (subtype != (mp3 ? MFAudioFormat_MP3 : MFAudioFormat_WMAudioV8) || channels != 1 || rate != kSampleRate) continue;
        const UINT32 bits = bytes * 8;
        const UINT32 distance = bits > bitrate ? bits - bitrate : bitrate - bits;
        if (distance < best) {
            best = distance;
            outputType_ = type;
        }
    }
    if (!outputType_) return MF_E_INVALIDMEDIATYPE;
    LUNA_CHECK(mft_->SetOutputType(0, outputType_.Get(), 0));
    if (mp3) LUNA_CHECK(mft_->SetInputType(0, input.Get(), 0));
    return begin();
}

}  // namespace luna
