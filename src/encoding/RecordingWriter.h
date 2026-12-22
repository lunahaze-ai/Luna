#pragma once
#include <mfapi.h>
#include <mfidl.h>
#include <wmcontainer.h>

#include <atomic>
#include <deque>

#include "platform/Common.h"

namespace luna {

// Interleaves already-encoded packets into an ASF (.wmv) file as they arrive.
// Thread-safe: the audio and video threads write concurrently.
//
// Windows' own ASF sink collects 64 KB before each write, which on a still screen
// is up to 17 seconds that a crash would lose. This writer hands every small ASF
// packet to Windows as soon as it is full.
class RecordingWriter {
public:
    HRESULT open(const wchar_t* path, IMFMediaType* video, IMFMediaType* audio);
    // Sound alone goes into a plain .mp3 file: a row of frames that can each be
    // played by themselves, without a header or an index.
    HRESULT openMp3(const wchar_t* path) { return createFile(path); }
    HRESULT writeVideo(IMFSample* packet) { return write(kVideoStream, packet); }
    HRESULT writeAudio(IMFSample* packet) { return write(kAudioStream, packet); }
    // Adds the seek index and the duration, then closes the file.
    HRESULT finalize();
    // Encoded payload so far; excludes a few percent of container overhead.
    uint64_t bytesWritten() const { return bytes_.load(std::memory_order_relaxed); }

private:
    enum : WORD { kAudioStream, kVideoStream, kStreams };

    // The multiplexer refuses packets that are several seconds older than what it
    // already has, for example when a slow audio device delays the sound. So a
    // stream that runs ahead waits here for the other one.
    struct Stream {
        std::deque<ComPtr<IMFSample>> waiting;
        Ticks newest = 0;
    };

    HRESULT createFile(const wchar_t* path);
    HRESULT write(WORD stream, IMFSample* packet);
    HRESULT multiplex(bool all);  // hands over what need not wait, in order of time
    HRESULT writePackets();       // everything the multiplexer has ready
    HRESULT writeHeader();
    HRESULT writeIndex();
    HRESULT finish();
    HRESULT append(IMFMediaBuffer* buffer);
    void close();

    SRWLOCK lock_ = SRWLOCK_INIT;
    std::atomic<uint64_t> bytes_{0};
    UniqueHandle file_;
    DWORD headerSize_ = 0;
    HRESULT failed_ = S_OK;  // after a failed write the file must not grow further
    Stream streams_[kStreams];
    ComPtr<IMFASFContentInfo> content_;
    ComPtr<IMFASFMultiplexer> multiplexer_;
    ComPtr<IMFASFIndexer> indexer_;
};

}  // namespace luna
