// Sending and receiving files over a serial or telnet line: XMODEM (checksum and CRC, 128 and 1K blocks), YMODEM
// (batches, with names and sizes) and ZMODEM (streaming, CRC-16 or CRC-32, restarting from where an error left off).
// The protocols are driven by the bytes that arrive and the time that passes, and hand back the bytes to send, so they
// can run over any line and be tested against each other.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tn::xfer {

enum class Protocol { XModem, XModem1K, YModem, ZModem };
const char* ProtocolName(Protocol p);

struct Status {
    bool finished = false, ok = false;
    std::string message;          // how it ended, or what it is waiting for
    std::string file;             // the file being sent or received
    uint64_t done = 0, total = 0;  // bytes of that file; total 0 when it isn't known
    int files = 0;                // files finished
};

class Transfer {
public:
    virtual ~Transfer() = default;
    virtual void Start(uint64_t nowMs) = 0;
    virtual void Received(const char* data, size_t size, uint64_t nowMs) = 0;
    virtual void Tick(uint64_t nowMs) = 0;
    // Tells the other side to stop (CAN, five times, as every one of these protocols understands), and stops.
    void Cancel(const std::string& why);
    std::string TakeOutgoing() {
        std::string s;
        s.swap(out_);
        return s;
    }
    size_t PendingOutgoing() const { return out_.size(); }
    const Status& status() const { return status_; }
    const std::vector<std::filesystem::path>& written() const { return written_; }
    // Bytes the other side still sends once it has finished, that aren't for the terminal ("OO" after ZMODEM).
    virtual std::string_view Trailer() const { return {}; }

protected:
    void Finish(bool ok, const std::string& message);
    std::string out_;
    Status status_;
    std::vector<std::filesystem::path> written_;
};

struct ReceiveOptions {
    std::filesystem::path folder;           // where files go
    std::string xmodemName = "xmodem.bin";  // XMODEM sends no name
    bool replaceXmodem = false;             // the name was chosen in a box that asked before replacing: replace it
    bool crc32 = true;                      // ZMODEM: offer CRC-32
};

std::unique_ptr<Transfer> MakeSender(Protocol p, std::vector<std::filesystem::path> files);
std::unique_ptr<Transfer> MakeReceiver(Protocol p, const ReceiveOptions& options);

// Whether `data` holds the start of a ZMODEM send (sz's ZRQINIT header), to start receiving at once.
bool LooksLikeZmodemSend(std::string_view data);
// Whether it holds a ZMODEM receiver's ZRINIT (rz waiting for files).
bool LooksLikeZmodemReceive(std::string_view data);

// A name from the other side, safe to save under: the last part of a path, without characters Windows forbids or
// names it reserves, never "." or "..". Empty names become "received.bin".
std::string SafeFileName(const std::string& name);
// `name` in `folder`, or "name (2).ext" and so on if that is taken.
std::filesystem::path FreePath(const std::filesystem::path& folder, const std::string& name);

uint16_t Crc16(const void* data, size_t size, uint16_t crc = 0);
uint32_t Crc32(const void* data, size_t size, uint32_t crc = 0);

// Bytes as a hex dump: "48 65 6C 6C 6F 0D 0A        Hello..", 16 to a line, CRLF after each.
std::string HexLines(const char* data, size_t size);

// Runs one transfer at a time over a line: feeds it what arrives, sends what it says, ticks it on a thread of its own
// and shows its progress in the terminal. Thread-safe.
class Runner {
public:
    // `write` sends bytes on the line as they are; `show` puts text in the terminal.
    Runner(std::function<void(const std::string&)> write, std::function<void(const std::string&)> show);
    ~Runner();
    Runner(const Runner&) = delete;
    Runner& operator=(const Runner&) = delete;

    bool Busy() const;
    // Starts it, unless another is running (false).
    bool Start(std::unique_ptr<Transfer> transfer, const std::string& what);
    // Bytes from the line: true if a transfer took them, rather than the terminal. With `autoReceive` set, a ZMODEM
    // send that begins starts receiving into that folder.
    bool Incoming(const char* data, size_t size);
    void SetAutoReceive(const std::filesystem::path& folder) {
        std::lock_guard<std::mutex> lock(mutex_);
        autoFolder_ = folder;
    }
    // Told why when a transfer fails (not when the user cancels it), on whichever thread finds out, which mustn't wait.
    void SetOnFailure(std::function<void(const std::string&)> tell) {
        std::lock_guard<std::mutex> lock(mutex_);
        onFailure_ = std::move(tell);
    }
    void Cancel(const std::string& why);
    void Stop();  // ends any transfer and the thread, for closing

private:
    void Loop();
    void Flush(uint64_t now);  // with mutex_ held

    std::function<void(const std::string&)> write_, show_, onFailure_;
    mutable std::mutex mutex_;
    std::unique_ptr<Transfer> transfer_;
    std::string what_;
    std::filesystem::path autoFolder_;
    std::thread thread_;
    std::string trailer_;  // still to be dropped, until trailerUntil_
    uint64_t trailerUntil_ = 0;
    bool stopping_ = false;
    uint64_t lastShown_ = 0, started_ = 0;
    bool lineOpen_ = false;  // the progress line has been started
};

}  // namespace tn::xfer
