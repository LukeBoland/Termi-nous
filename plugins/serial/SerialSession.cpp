#include "SerialSession.h"
#include "ErrorLog.h"

#include <algorithm>
#include <chrono>

#include "Utf.h"

namespace tn {

bool SerialSession::Open(std::string& error) {
    if (cfg_.port.empty()) {
        error = "No port was chosen.";
        return false;
    }
    const std::wstring device = L"\\\\.\\" + Utf8ToWide(cfg_.port);
    comm_ = CreateFileW(device.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (comm_ == INVALID_HANDLE_VALUE) {
        error = "Failed to open " + cfg_.port + ": " + WideToUtf8(LastErrorMessage());
        return false;
    }
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(comm_, &dcb)) {
        error = cfg_.port + " didn't answer as a serial port should: " + WideToUtf8(LastErrorMessage());
        CloseHandle(comm_);
        comm_ = INVALID_HANDLE_VALUE;
        return false;
    }
    dcb.BaudRate = static_cast<DWORD>(cfg_.baudRate);
    dcb.ByteSize = static_cast<BYTE>(std::clamp(cfg_.dataBits, 5, 8));
    dcb.Parity = cfg_.parity == "odd"     ? ODDPARITY
                 : cfg_.parity == "even"  ? EVENPARITY
                 : cfg_.parity == "mark"  ? MARKPARITY
                 : cfg_.parity == "space" ? SPACEPARITY
                                          : NOPARITY;
    dcb.StopBits = cfg_.stopBits == "1.5" ? ONE5STOPBITS : cfg_.stopBits == "2" ? TWOSTOPBITS : ONESTOPBIT;
    dcb.fOutxCtsFlow = cfg_.flowControl == "rtscts";
    dcb.fRtsControl = cfg_.flowControl == "rtscts" ? RTS_CONTROL_HANDSHAKE : RTS_CONTROL_ENABLE;
    dcb.fOutxDsrFlow = cfg_.flowControl == "dtrdsr";
    dcb.fDtrControl = cfg_.flowControl == "dtrdsr" ? DTR_CONTROL_HANDSHAKE : DTR_CONTROL_ENABLE;
    dcb.fOutX = dcb.fInX = cfg_.flowControl == "xonxoff";
    if (!SetCommState(comm_, &dcb)) {
        error = cfg_.port + " didn't accept these settings (" + std::to_string(cfg_.baudRate) + " baud, " +
                std::to_string(cfg_.dataBits) + " data bits, parity " + cfg_.parity + ", " + cfg_.stopBits +
                " stop bits): " + WideToUtf8(LastErrorMessage());
        CloseHandle(comm_);
        comm_ = INVALID_HANDLE_VALUE;
        return false;
    }
    COMMTIMEOUTS to{};
    to.ReadIntervalTimeout = 20;
    to.ReadTotalTimeoutConstant = 50;
    to.WriteTotalTimeoutMultiplier = 10;
    to.WriteTotalTimeoutConstant = 50;
    if (!SetCommTimeouts(comm_, &to)) {  // without them a read could wait for ever
        error = cfg_.port + " didn't accept time limits: " + WideToUtf8(LastErrorMessage());
        CloseHandle(comm_);
        comm_ = INVALID_HANDLE_VALUE;
        return false;
    }

    alive_ = true;
    reading_ = true;
    // Text is sent on its own thread, since writing can wait on flow control and the delays.
    writer_.Start(
        [this](const char* p, size_t n) {
            DWORD written = 0;
            return WriteFile(comm_, p, static_cast<DWORD>(n), &written, nullptr) != FALSE;
        },
        cfg_.charDelayMs, cfg_.lineDelayMs);
    const std::string banner =
        "\x1b[36m[Connected to " + cfg_.port + " @ " + std::to_string(cfg_.baudRate) + " baud]\x1b[0m\r\n";
    if (onData_) onData_(banner.data(), banner.size());
    reader_ = std::thread([this] { ReaderLoop(); });
    return true;
}

void SerialSession::Write(const std::string& typed) {
    if (!alive_ || comm_ == INVALID_HANDLE_VALUE || typed.empty()) return;
    std::string data = typed;
    if (typed == "\r") data = cfg_.newline == "crlf" ? "\r\n" : cfg_.newline == "lf" ? "\n" : "\r";
    writer_.Write(data);
    if (cfg_.localEcho && onData_) {
        // Enter types a bare CR, which on the screen would only go back to the start of the line: shown as a new line.
        std::string shown;
        shown.reserve(typed.size() + 8);
        for (size_t i = 0; i < typed.size(); ++i) {
            shown.push_back(typed[i]);
            if (typed[i] == '\r' && (i + 1 >= typed.size() || typed[i + 1] != '\n')) shown.push_back('\n');
        }
        onData_(shown.data(), shown.size());
    }
}

void SerialSession::WriteRaw(const std::string& bytes) {
    if (alive_ && comm_ != INVALID_HANDLE_VALUE && !bytes.empty()) writer_.Write(bytes);
}

void SerialSession::Close() {
    closing_ = true;
    alive_ = false;
    writer_.Stop([](std::thread& t) { CancelSynchronousIo(t.native_handle()); });
    // The reader stops before the port is closed: closed first, a read it was about to start would use a handle that
    // may already belong to something else opened meanwhile. Its read is cancelled until it has left (one cancel can
    // come just before the read starts); the read timeouts end it within 50 ms anyway.
    if (reader_.joinable() && reader_.get_id() == std::this_thread::get_id()) {
        reader_.detach();  // closed from its own exit callback: it reads no more, as alive_ is false
    } else if (reader_.joinable()) {
        while (reading_) {
            CancelSynchronousIo(reader_.native_handle());
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        reader_.join();
    }
    if (comm_ != INVALID_HANDLE_VALUE) {
        CloseHandle(comm_);
        comm_ = INVALID_HANDLE_VALUE;
    }
}

void SerialSession::ReaderLoop() {
    char buf[1024];
    std::string why;
    while (alive_) {
        DWORD n = 0;
        if (!ReadFile(comm_, buf, sizeof(buf), &n, nullptr)) {  // closed, or the device went away
            const DWORD error = GetLastError();
            Guarded("Reading a serial port", [&] { why = WideToUtf8(LastErrorMessage(error)); });
            break;
        }
        if (n > 0 && onData_) Guarded("Showing what a serial port sent", [&] { onData_(buf, n); });
    }
    alive_ = false;
    // Only when it ended by itself, such as the device being unplugged.
    if (!closing_) {
        Guarded("Telling about a serial port", [&] {
            LogError(cfg_.port + " stopped", why);
            const std::string text = "\r\n\x1b[91m[" + cfg_.port + " stopped: " + why + " Was the device unplugged?]\x1b[0m\r\n";
            if (onData_) onData_(text.data(), text.size());
        });
        // Last, as this can be deleted in it.
        const auto exit = onExit_;
        reading_ = false;
        if (exit) exit(1);
        return;
    }
    reading_ = false;
}

}  // namespace tn
