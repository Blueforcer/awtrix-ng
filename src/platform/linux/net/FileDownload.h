#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace awtrix::net {
// How far one download got, for a reader of the file while it loads: the download's thread writes
// it, any thread reads it, and the open file keeps what arrived readable after it is removed.
class DownloadProgress {
 public:
  enum class State : uint8_t { Loading, Done, Failed };
  DownloadProgress() = default;
  ~DownloadProgress();
  DownloadProgress(const DownloadProgress&) = delete;
  DownloadProgress& operator=(const DownloadProgress&) = delete;

  // Ask state() before bytes(): once it says Done, bytes() counts the whole file.
  State state() const { return state_.load(std::memory_order_acquire); }
  std::size_t bytes() const { return bytes_.load(std::memory_order_acquire); }
  // Up to max bytes from offset, within bytes(); -1 when the file cannot be read.
  long read(std::size_t offset, uint8_t* out, std::size_t max) const;

  // The writer: the file it writes, each block once it is written, and how the download ended.
  // Only the first end counts.
  bool attach(const std::string& path);
  void wrote(std::size_t count);
  void end(bool complete);

 private:
  int fd_ = -1;
  std::atomic<std::size_t> bytes_{0};
  std::atomic<State> state_{State::Loading};
};

// Fetches one HTTP(S) resource into a private temporary file on its own thread. start() and
// cancel() drop the download before without waiting for the network; a result only ever belongs
// to the generation start() returned.
class FileDownload {
 public:
  struct Limits {
    std::size_t maxBytes = 0;
    // From connecting to the last byte, redirects included.
    int64_t timeoutMs = 0;
    bool followRedirects = false;
    // Whether more bytes still fit next to what is written: asked once with the size
    // Content-Length announces, then before every block. false stops the download; empty: no
    // check. Called on the download's thread.
    std::function<bool(std::size_t more)> room;
    // How long the server may send nothing.
    int quietSec = 5;
  };
  // For one download whose sender may pause, such as an answer Home Assistant still writes: each
  // value above zero replaces the limit of the same name.
  struct Wait {
    int64_t timeoutMs = 0;
    int quietSec = 0;
  };
  enum class Failure : uint8_t { None, Network, Status, TooLarge, NoRoom, Empty };
  struct Result {
    uint64_t generation = 0;
    std::string path;
    Failure failure = Failure::None;
    int status = 0;
    bool success() const { return failure == Failure::None; }
  };
  FileDownload(const std::string& directory, const std::string& prefix, Limits limits);
  ~FileDownload();
  // origin is "http(s)://host[:port]", target the path and query.
  uint64_t start(std::string origin, std::string target, Wait wait);
  uint64_t start(std::string origin, std::string target) {
    return start(std::move(origin), std::move(target), Wait{});
  }
  // Ends the download; its progress says Failed unless it was already Done.
  void cancel();
  // The progress of the download start() began last, for playing it while it loads; empty after
  // cancel() and once poll() handed out its result.
  std::shared_ptr<const DownloadProgress> progress() const;
  // A finished download; its file belongs to the caller from here on.
  bool poll(Result& result);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace awtrix::net
