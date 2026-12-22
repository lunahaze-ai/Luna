#pragma once
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include "platform/Common.h"

namespace luna {

struct VideoFormat {
    UINT32 width = 0;
    UINT32 height = 0;
    UINT32 fps = 0;
    UINT32 bitrate = 0;
};

// Thin wrapper over a synchronous Windows Media encoder MFT.
class MftEncoder {
public:
    // Submits one input sample. Call next() until it returns S_FALSE afterwards.
    HRESULT submit(IMFSample* sample);
    // S_OK: *packet holds one encoded packet. S_FALSE: more input is needed.
    HRESULT next(IMFSample** packet);
    HRESULT drain();
    IMFMediaType* outputType() const { return outputType_.Get(); }

protected:
    HRESULT begin();

    ComPtr<IMFTransform> mft_;
    ComPtr<IMFMediaType> outputType_;

private:
    // The encoder asks for worst-case output buffers, so one is reused and only
    // the bytes actually produced are copied into the packet handed onwards.
    ComPtr<IMFSample> scratch_;
    ComPtr<IMFMediaBuffer> scratchBuffer_;
};

// Windows Media Video at constant quality, I420 (planar YUV 4:2:0) input.
class VideoEncoder : public MftEncoder {
public:
    HRESULT open(const VideoFormat& format, bool soft = false);
    // Continues with softer or sharp pictures. Restarts the encoder, which takes
    // about 10 ms; the next frame becomes a key frame.
    HRESULT setSoft(bool soft) { return open(format_, soft); }
    HRESULT requestKeyFrame();  // the next submitted frame becomes one

private:
    VideoFormat format_;
};

class AudioEncoder : public MftEncoder {
public:
    enum class Format { Wma, Mp3 };
    static constexpr UINT32 kSampleRate = 44100;
    HRESULT open(UINT32 bitrate, Format format = Format::Wma);  // mono, 16-bit PCM input
};

}  // namespace luna
