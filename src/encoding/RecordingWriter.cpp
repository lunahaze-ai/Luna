#include "encoding/RecordingWriter.h"

namespace luna {

namespace {

// How far one stream may run ahead of the other in the file.
constexpr Ticks kLead = 2 * kTicksPerSecond;

Ticks timeOf(IMFSample* packet) {
    LONGLONG time = 0;
    packet->GetSampleTime(&time);
    return time;
}

HRESULT addStream(IMFASFProfile* profile, IMFMediaType* type, WORD number) {
    ComPtr<IMFASFStreamConfig> config;
    LUNA_CHECK(profile->CreateStream(type, &config));
    LUNA_CHECK(config->SetStreamNumber(number + 1));
    return profile->SetStream(config.Get());
}

HRESULT lastError() { return HRESULT_FROM_WIN32(GetLastError()); }

}  // namespace

HRESULT RecordingWriter::open(const wchar_t* path, IMFMediaType* video, IMFMediaType* audio) {
    ComPtr<IMFASFProfile> profile;
    LUNA_CHECK(MFCreateASFProfile(&profile));
    LUNA_CHECK(addStream(profile.Get(), audio, kAudioStream));
    LUNA_CHECK(addStream(profile.Get(), video, kVideoStream));
    LUNA_CHECK(MFCreateASFContentInfo(&content_));
    LUNA_CHECK(content_->SetProfile(profile.Get()));

    LUNA_CHECK(MFCreateASFMultiplexer(&multiplexer_));
    // By default the multiplexer silently discards packets that burst above the
    // nominal bitrate, which corrupts every following delta frame. Let it raise
    // the declared bitrate instead.
    LUNA_CHECK(multiplexer_->SetFlags(MFASF_MULTIPLEXER_AUTOADJUST_BITRATE));
    LUNA_CHECK(multiplexer_->Initialize(content_.Get()));

    LUNA_CHECK(MFCreateASFIndexer(&indexer_));
    LUNA_CHECK(indexer_->SetFlags(MFASF_INDEXER_WRITE_NEW_INDEX));
    LUNA_CHECK(indexer_->Initialize(content_.Get()));

    LUNA_CHECK(createFile(path));
    return writeHeader();
}

HRESULT RecordingWriter::createFile(const wchar_t* path) {
    const HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return lastError();
    file_.reset(file);
    return S_OK;
}

HRESULT RecordingWriter::append(IMFMediaBuffer* buffer) {
    BYTE* data = nullptr;
    DWORD length = 0, written = 0;
    LUNA_CHECK(buffer->Lock(&data, nullptr, &length));
    const HRESULT hr = WriteFile(file_.get(), data, length, &written, nullptr) ? S_OK : lastError();
    buffer->Unlock();
    if (SUCCEEDED(hr) && written != length) return HRESULT_FROM_WIN32(ERROR_DISK_FULL);
    return hr;
}

// Written once provisionally, so an interrupted file can be played, and again at
// the end with the duration. Its size stays the same.
HRESULT RecordingWriter::writeHeader() {
    DWORD size = 0;
    LUNA_CHECK(content_->GenerateHeader(nullptr, &size));
    if (headerSize_ && size != headerSize_) return E_UNEXPECTED;
    headerSize_ = size;
    ComPtr<IMFMediaBuffer> buffer;
    LUNA_CHECK(MFCreateMemoryBuffer(size, &buffer));
    LUNA_CHECK(content_->GenerateHeader(buffer.Get(), &size));
    if (!SetFilePointerEx(file_.get(), {}, nullptr, FILE_BEGIN)) return lastError();
    return append(buffer.Get());
}

HRESULT RecordingWriter::write(WORD stream, IMFSample* packet) {
    DWORD length = 0;
    packet->GetTotalLength(&length);
    bytes_.fetch_add(length, std::memory_order_relaxed);
    LockGuard guard(lock_);
    if (!file_) return E_UNEXPECTED;
    if (FAILED(failed_)) return failed_;
    if (!multiplexer_) {
        ComPtr<IMFMediaBuffer> buffer;
        failed_ = packet->ConvertToContiguousBuffer(&buffer);
        if (SUCCEEDED(failed_)) failed_ = append(buffer.Get());
        return failed_;
    }
    streams_[stream].waiting.emplace_back(packet);
    streams_[stream].newest = timeOf(packet);
    failed_ = multiplex(false);
    return failed_;
}

HRESULT RecordingWriter::multiplex(bool all) {
    for (;;) {
        WORD next = kStreams;
        for (WORD i = 0; i < kStreams; ++i) {
            const auto& waiting = streams_[i].waiting;
            if (!waiting.empty() && (next == kStreams || timeOf(waiting.front().Get()) < timeOf(streams_[next].waiting.front().Get()))) next = i;
        }
        if (next == kStreams) return S_OK;
        auto& waiting = streams_[next].waiting;
        if (!all && timeOf(waiting.front().Get()) > streams_[kVideoStream - next].newest + kLead) return S_OK;
        LUNA_CHECK(multiplexer_->ProcessSample(next + 1, waiting.front().Get(), 0));
        waiting.pop_front();
        LUNA_CHECK(writePackets());
    }
}

HRESULT RecordingWriter::writePackets() {
    for (DWORD status = ASF_STATUSFLAGS_INCOMPLETE; status & ASF_STATUSFLAGS_INCOMPLETE;) {
        ComPtr<IMFSample> packet;
        LUNA_CHECK(multiplexer_->GetNextPacket(&status, &packet));
        if (!packet) continue;
        LUNA_CHECK(indexer_->GenerateIndexEntries(packet.Get()));
        ComPtr<IMFMediaBuffer> buffer;
        LUNA_CHECK(packet->ConvertToContiguousBuffer(&buffer));
        LUNA_CHECK(append(buffer.Get()));
    }
    return S_OK;
}

HRESULT RecordingWriter::writeIndex() {
    LUNA_CHECK(indexer_->CommitIndex(content_.Get()));
    QWORD size = 0;
    LUNA_CHECK(indexer_->GetIndexWriteSpace(&size));
    if (!size) return S_OK;
    ComPtr<IMFMediaBuffer> buffer;
    LUNA_CHECK(MFCreateMemoryBuffer(static_cast<DWORD>(size), &buffer));
    LUNA_CHECK(indexer_->GetCompletedIndex(buffer.Get(), 0));
    return append(buffer.Get());
}

HRESULT RecordingWriter::finish() {
    LUNA_CHECK(failed_);
    if (!multiplexer_) return S_OK;
    LUNA_CHECK(multiplex(true));
    LUNA_CHECK(multiplexer_->Flush());
    LUNA_CHECK(writePackets());
    LUNA_CHECK(multiplexer_->End(content_.Get()));
    LUNA_CHECK(writeIndex());
    return writeHeader();
}

HRESULT RecordingWriter::finalize() {
    LockGuard guard(lock_);
    if (!file_) return E_UNEXPECTED;
    const HRESULT hr = finish();
    close();
    return hr;
}

void RecordingWriter::close() {
    file_.reset();
    for (Stream& s : streams_) s.waiting.clear();
    indexer_.Reset();
    multiplexer_.Reset();
    content_.Reset();
}

}  // namespace luna
