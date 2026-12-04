#include "SerialSession.h"

#include <algorithm>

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
        error = "GetCommState failed on " + cfg_.port;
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
        error = "SetCommState failed on " + cfg_.port;
        CloseHandle(comm_);
        comm_ = INVALID_HANDLE_VALUE;
        return false;
    }
    COMMTIMEOUTS to{};
    to.ReadIntervalTimeout = 20;
    to.ReadTotalTimeoutConstant = 50;
    to.WriteTotalTimeoutMultiplier = 10;
    to.WriteTotalTimeoutConstant = 50;
    SetCommTimeouts(comm_, &to);

    alive_ = true;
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
    if (cfg_.localEcho && onData_) onData_(typed.data(), typed.size());
}

void SerialSession::WriteRaw(const std::string& bytes) {
    if (alive_ && comm_ != INVALID_HANDLE_VALUE && !bytes.empty()) writer_.Write(bytes);
}

void SerialSession::Close() {
    closing_ = true;
    alive_ = false;
    writer_.Stop([](std::thread& t) { CancelSynchronousIo(t.native_handle()); });
    if (comm_ != INVALID_HANDLE_VALUE) {
        CancelIoEx(comm_, nullptr);
        CloseHandle(comm_);
        comm_ = INVALID_HANDLE_VALUE;
    }
    if (reader_.joinable()) reader_.join();
}

void SerialSession::ReaderLoop() {
    char buf[1024];
    while (alive_) {
        DWORD n = 0;
        if (!ReadFile(comm_, buf, sizeof(buf), &n, nullptr)) break;  // closed, or the device went away
        if (n > 0 && onData_) onData_(buf, n);
    }
    alive_ = false;
    // Only when it ended by itself, such as the device being unplugged.
    if (!closing_ && onExit_) onExit_(0);
}

}  // namespace tn
