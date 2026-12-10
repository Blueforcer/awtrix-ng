#include "platform/linux/net/FileDownload.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "platform/host/Files.h"
#include "platform/linux/host/vendor/httplib.h"
#include "platform/linux/net/HttpClient.h"
#include "platform/posix/Files.h"

namespace awtrix::net {
DownloadProgress::~DownloadProgress() {
  if (fd_ >= 0) ::close(fd_);
}
long DownloadProgress::read(std::size_t offset, uint8_t* out, std::size_t max) const {
  const std::size_t written = bytes();
  if (offset >= written || max == 0) return 0;
  const std::size_t count = std::min(max, written - offset);
  for (;;) {
    const ssize_t n = ::pread(fd_, out, count, static_cast<off_t>(offset));
    if (n >= 0) return static_cast<long>(n);
    if (errno != EINTR) return -1;
  }
}
bool DownloadProgress::attach(const std::string& path) {
  if (fd_ < 0) fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  return fd_ >= 0;
}
void DownloadProgress::wrote(std::size_t count) {
  bytes_.fetch_add(count, std::memory_order_release);
}
void DownloadProgress::end(bool complete) {
  State loading = State::Loading;
  state_.compare_exchange_strong(loading, complete ? State::Done : State::Failed, std::memory_order_acq_rel);
}
struct FileDownload::Impl {
  Limits limits;
  posix::PrivateTemporaryDirectory folder;
  std::string origin, target;
  Wait wait;
  std::mutex mutex;
  std::condition_variable changed;
  std::thread thread;
  bool quit = false, pending = false, ready = false;
  uint64_t generation = 0;
  uint64_t files = 0;
  Result result;
  std::shared_ptr<DownloadProgress> progress;
  SocketInterrupt interrupt;
  Impl(const std::string& dir, const std::string& prefix, Limits l) : limits(std::move(l)), folder(dir, prefix) {
    thread = std::thread([this] { run(); });
  }
  ~Impl() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      quit = true;
      ++generation;
      interrupt.interrupt();
    }
    changed.notify_one();
    thread.join();
  }
  bool current(uint64_t g) {
    std::lock_guard<std::mutex> lock(mutex);
    return !quit && generation == g;
  }
  void run() {
    for (;;) {
      std::unique_lock<std::mutex> lock(mutex);
      changed.wait(lock, [&] { return quit || pending; });
      if (quit) return;
      const uint64_t g = generation;
      const std::string path = target;
      const Wait patience = wait;
      const std::shared_ptr<DownloadProgress> written = progress;
      httplib::Client connection(origin);
      pending = false;
      // A cancel from here on interrupts this download: it moves the generation on under the
      // same lock.
      interrupt.rearm();
      lock.unlock();
      configure(connection, {patience.timeoutMs > 0 ? patience.timeoutMs : limits.timeoutMs, 5,
                             limits.followRedirects, patience.quietSec > 0 ? patience.quietSec : limits.quietSec});
      interrupt.watch(connection);
      std::string file;
      os::OutFile out;
      for (int attempt = 0; folder.valid() && !out.valid() && attempt < 16; ++attempt) {
        file = folder.path() + "/file-" + std::to_string(++files);
        out = os::OutFile::create(file, true);
        if (!out.exists()) break;
      }
      Failure failure = Failure::Network;
      int status = 0;
      // A reader that plays the file while it loads reads it through the progress; one that
      // cannot open it fails there, the download goes on.
      if (out.valid()) written->attach(file);
      if (out.valid() && current(g)) {
        ResponseState received;
        RoomWatch room(limits.room);
        const BodyPolicy policy{limits.maxBytes, [&](int, const std::string&) { return current(g); },
                                [&](std::size_t more) { return room.fits(more); }};
        auto response = receive200(connection, path, policy, received,
            [&](const char* bytes, std::size_t count) {
              if (!current(g) || !room.write(out, bytes, count)) return false;
              written->wrote(count);
              return true;
            });
        status = received.status;
        if (received.tooLarge) failure = Failure::TooLarge;
        else if (room.noRoom()) failure = Failure::NoRoom;
        else if (status != 200 && status != 0) failure = Failure::Status;
        else if (response && response->status == 200)
          failure = received.receivedBytes > 0 ? Failure::None : Failure::Empty;
      }
      const bool created = out.valid();
      out.close();
      interrupt.release();
      lock.lock();
      bool kept = false;
      if (generation == g && !quit) {
        if (!result.path.empty()) ::unlink(result.path.c_str());
        kept = failure == Failure::None;
        result = {g, kept ? file : "", failure, status};
        ready = true;
      }
      // Under the lock, so a cancel() cannot come between the result and the progress.
      written->end(kept);
      lock.unlock();
      if (!kept && created) ::unlink(file.c_str());
    }
  }
};
FileDownload::FileDownload(const std::string& directory, const std::string& prefix, Limits limits)
    : impl_(new Impl(directory, prefix, std::move(limits))) {}
FileDownload::~FileDownload() = default;
uint64_t FileDownload::start(std::string origin, std::string target, Wait wait) {
  cancel();
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->origin = std::move(origin);
  impl_->target = std::move(target);
  impl_->wait = wait;
  impl_->progress = std::make_shared<DownloadProgress>();
  impl_->pending = true;
  impl_->changed.notify_one();
  return impl_->generation;
}
void FileDownload::cancel() {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  ++impl_->generation;
  impl_->pending = impl_->ready = false;
  impl_->interrupt.interrupt();
  if (!impl_->result.path.empty()) ::unlink(impl_->result.path.c_str());
  impl_->result = {};
  if (impl_->progress) impl_->progress->end(false);
  impl_->progress.reset();
}
std::shared_ptr<const DownloadProgress> FileDownload::progress() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->progress;
}
bool FileDownload::poll(Result& result) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (!impl_->ready) return false;
  result = std::move(impl_->result);
  impl_->result = {};
  impl_->ready = false;
  // The download is over: its progress stays only with a reader that holds it, and with it the open
  // file.
  impl_->progress.reset();
  return true;
}
}  // namespace awtrix::net
