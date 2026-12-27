#pragma once

#include <iostream>
#include <vector>
#include <string>
#include <windows.h>
#include <setupapi.h>
#include <devguid.h>
#include <regex>
#include <cstdint>
#include <cstring>
#include "UIhandler.h"
#include <algorithm>
#include <iomanip>
#include <chrono>
#include <mutex>

#pragma comment(lib, "setupapi.lib")

constexpr uint16_t SCREEN_POINTS_CAP = 2000;

/* Structure: 
    Idx 0:              sync header (1)
    Idx 1:              voltage mode (1)
    Idx 2&3:            period_us (2)
    Idx 4&5:            duty cycle (2)
    Idx 6&7:            payload size (2)
    Idx 8:              start of frame indicator used for trigger mode (1)
    Idx 9:              live data or static data indicator (0 -> live data, 1 -> static data) (1)
    Idx 10&11:          index of the starting sample (last live data point) in the static data array (2)
    Idx 12:             Batch size (number of samples required to construct the last live data point in decimation) of the starting sample in static data array (1)
    Idx 13:             pair data indicator (1 -> pair data, 0 -> single data) (1)
    Idx 14&15:          sampling rate in SPS (2)
    Idx 16 to onwards:  decimated adc reading (<= USB_SAMPLES)
*/
#define USB_HEADER_WORDS 16

#define STATIC_DATA_MAX_LEN 90000

class RPSerial {
private:
    int baudRate;
    UIhandler& UI;

    // RP2040 commands
    uint8_t oscilloscopeStreamByte = 1;
    uint8_t voltmeterStreamByte = 2;
    uint8_t streamStopByte = 3;
    uint8_t calibConstReqByte = 4;
    uint8_t pingByte = 5;
    uint8_t timeFrameSetByte = 6;
    uint8_t peakDetectionByte = 11;
    uint8_t oversamplingByte = 12;
    uint8_t ossRollByte = 13;
    uint8_t ossTriggerByte = 14;
    uint8_t ossRecordByte = 15;
    uint8_t triggerRisingSetByte = 16;
    uint8_t triggerFallingSetByte = 17;
    uint8_t triggerAutoByte = 18;
    uint8_t triggerManualByte = 19;
    uint8_t triggerThreshSetByte = 20;
    uint8_t staticSampleReqByte = 21;

    // RP2040 states and ports
    bool rpConnected = false;
    std::string rpPortName;

    HANDLE hStream = INVALID_HANDLE_VALUE; // Persistent handle for streaming
    std::vector<uint8_t> streamRXBuffer;   // Buffer to stitch fragmented USB packets

    uint8_t prev_voltage_mode; // to keep track of voltage mode change
    uint8_t current_voltage_mode = 0; // current rp2040 voltage mode 
    bool is_first_voltage_mode = true; // becomes false when the initial voltage mode data is sent to the UI

    std::chrono::steady_clock::time_point last_analytics_update_time; // last time when JS was notified about signal analytics

    float min_volt, max_volt, period_ms, duty_cycle, frequency, vpp; // signal analytics variables

    float voltArray_trigger[SCREEN_POINTS_CAP]; // stores the actual input voltages in TRIGGER mode for a complete single frame
    uint16_t voltArray_trigger_elements_written = 0; // number of elements written to voltArray_trigger

    // Stores the static samples retrived from rp2040
    // Can store a maximum of 90K samples, corresponding to 45ms of data at 2MSPS
    float static_samples_data[STATIC_DATA_MAX_LEN];

    std::mutex streamMutex;
    struct TEMP_hStream {
        std::unique_lock<std::mutex> lock;
        HANDLE target = INVALID_HANDLE_VALUE;
        bool openedTemp = false;
    };

    // Builds and writes a strict 9-byte little-endian packet sent to the rp2040: [cmd, b0, b1, b2, b3, b4, b5, b6, b7]
    bool sendCommand(HANDLE hSerial, uint8_t cmd, double payload = 0) {
        if (hSerial == INVALID_HANDLE_VALUE) return false;

        uint8_t packet[9];
        packet[0] = cmd;
        std::memcpy(&packet[1], &payload, sizeof(double));

        DWORD totalWritten = 0;
        while (totalWritten < sizeof(packet)) {
            DWORD bytesWritten = 0;
            if (!WriteFile(hSerial, packet + totalWritten, sizeof(packet) - totalWritten, &bytesWritten, NULL) || bytesWritten == 0) {
                return false;
            }
            totalWritten += bytesWritten;
        }
        return true;
    }

    // Reads an exact number of bytes or returns false on timeout/error
    bool readExact(HANDLE hSerial, uint8_t* dst, DWORD expectedBytes, DWORD overallTimeoutMs = 300) {
        DWORD totalRead = 0;
        ULONGLONG startTick = GetTickCount64();

        while (totalRead < expectedBytes) {
            if (GetTickCount64() - startTick >= overallTimeoutMs) {
                return false;
            }

            DWORD bytesRead = 0;
            if (!ReadFile(hSerial, dst + totalRead, expectedBytes - totalRead, &bytesRead, NULL)) {
                return false;
            }
            if (bytesRead == 0) {
                return false; // COMMTIMEOUTS expired
            }
            totalRead += bytesRead;
        }
        return true;
    }

    // opens port and sets up DCB
    HANDLE openAndConfigureSerial(const std::string& portName) {
        HANDLE hSerial = CreateFileA(
            portName.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            NULL,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            NULL
        );

        if (hSerial == INVALID_HANDLE_VALUE) {
            std::cout << "[RPSerial] CreateFileA failed on " << portName
                      << " (GetLastError=" << GetLastError() << ")\n";
            return INVALID_HANDLE_VALUE;
        }

        DCB dcb = {0};
        dcb.DCBlength = sizeof(dcb);
        if (GetCommState(hSerial, &dcb)) {
            dcb.BaudRate = this->baudRate; // Never use 1200
            dcb.ByteSize = 8;
            dcb.StopBits = ONESTOPBIT;
            dcb.Parity   = NOPARITY;
            dcb.fBinary  = TRUE;
            dcb.fOutxCtsFlow = FALSE;
            dcb.fOutxDsrFlow = FALSE;
            dcb.fOutX    = FALSE;
            dcb.fInX     = FALSE;
            dcb.fDtrControl = DTR_CONTROL_ENABLE;
            dcb.fRtsControl = RTS_CONTROL_ENABLE;

            if (!SetCommState(hSerial, &dcb)) {
                std::cout << "[RPSerial] SetCommState failed (GetLastError=" << GetLastError() << ")\n";
            }
        } else {
            std::cout << "[RPSerial] GetCommState failed (GetLastError=" << GetLastError() << ")\n";
        }

        // Explicitly force usbser.sys to emit USB SET_CONTROL_LINE_STATE (DTR=1, RTS=1)
        EscapeCommFunction(hSerial, SETDTR);
        EscapeCommFunction(hSerial, SETRTS);

        return hSerial;
    }

    // scans Windows for the hardcoded RP2040 Hardware ID
    std::vector<std::string> getCandidatePorts() {
        std::vector<std::string> matchingPorts;
        HDEVINFO hDevInfo = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, 0, 0, DIGCF_PRESENT);
        if (hDevInfo == INVALID_HANDLE_VALUE) return matchingPorts;

        SP_DEVINFO_DATA devInfoData;
        devInfoData.cbSize = sizeof(SP_DEVINFO_DATA);
        std::regex comRegex(R"((COM\d+))", std::regex_constants::icase);

        for (DWORD i = 0; SetupDiEnumDeviceInfo(hDevInfo, i, &devInfoData); ++i) {
            char hardwareId[512] = {0};
            if (!SetupDiGetDeviceRegistryPropertyA(
                    hDevInfo, &devInfoData, SPDRP_HARDWAREID, NULL,
                    (PBYTE)hardwareId, sizeof(hardwareId) - 2, NULL)) {
                continue;
            }

            // SPDRP_HARDWAREID is REG_MULTI_SZ (null-separated strings, ending in \0\0)
            bool vidPidMatched = false;
            for (const char* p = hardwareId; *p != '\0'; p += std::strlen(p) + 1) {
                std::string entry(p);
                for (char& c : entry) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (entry.find("VID_2E8A&PID_1697") != std::string::npos) {
                    vidPidMatched = true;
                    break;
                }
            }

            if (vidPidMatched) {
                char friendlyName[256] = {0};
                if (SetupDiGetDeviceRegistryPropertyA(
                        hDevInfo, &devInfoData, SPDRP_FRIENDLYNAME, NULL,
                        (PBYTE)friendlyName, sizeof(friendlyName) - 1, NULL)) {
                    std::smatch match;
                    std::string friendlyStr(friendlyName);
                    if (std::regex_search(friendlyStr, match, comRegex)) {
                        matchingPorts.push_back("\\\\.\\" + match[1].str());
                    }
                }
            }
        }

        SetupDiDestroyDeviceInfoList(hDevInfo);
        return matchingPorts;
    }

    // returns true if the mentioned port is found
    bool isPortPresent(const std::string& portName) {
        std::string cleanTarget = portName;
        if (cleanTarget.rfind(R"(\\.\)", 0) == 0) cleanTarget = cleanTarget.substr(4);

        HDEVINFO hDevInfo = SetupDiGetClassDevs(&GUID_DEVCLASS_PORTS, 0, 0, DIGCF_PRESENT);
        if (hDevInfo == INVALID_HANDLE_VALUE) return false;

        SP_DEVINFO_DATA devInfoData;
        devInfoData.cbSize = sizeof(SP_DEVINFO_DATA);
        std::regex comRegex(R"((COM\d+))", std::regex_constants::icase);

        bool portFound = false;
        for (DWORD i = 0; SetupDiEnumDeviceInfo(hDevInfo, i, &devInfoData); ++i) {
            char friendlyName[256] = {0};
            if (SetupDiGetDeviceRegistryPropertyA(hDevInfo, &devInfoData, SPDRP_FRIENDLYNAME, NULL, (PBYTE)friendlyName, sizeof(friendlyName), NULL)){
                std::smatch match;
                std::string friendlyStr(friendlyName);
                if (std::regex_search(friendlyStr, match, comRegex)) {
                    std::string detectedPort = match[1].str();
                    if (_stricmp(detectedPort.c_str(), cleanTarget.c_str()) == 0) {
                        portFound = true;
                        break;
                    }
                }
            }
        }
        SetupDiDestroyDeviceInfoList(hDevInfo);
        return portFound;
    }

    // configures timeouts for serial communication
    void setSerialTimeouts(HANDLE hSerial, DWORD readInterval, DWORD readTotalConst, DWORD writeTotalConst, DWORD readTotalMult = 0) {
        COMMTIMEOUTS timeouts = {0};
        timeouts.ReadIntervalTimeout = readInterval;
        timeouts.ReadTotalTimeoutConstant = readTotalConst;
        timeouts.ReadTotalTimeoutMultiplier = readTotalMult;
        timeouts.WriteTotalTimeoutConstant = writeTotalConst;
        timeouts.WriteTotalTimeoutMultiplier = 0;
        SetCommTimeouts(hSerial, &timeouts);
    }

    // Clears Windows driver queues and drains any leftover bytes already in transit
    void drainRxBuffer(HANDLE hSerial) {
        PurgeComm(hSerial, PURGE_RXCLEAR | PURGE_TXCLEAR);
        setSerialTimeouts(hSerial, MAXDWORD, 0, 0);
        uint8_t trash[256];
        DWORD trashRead = 0;
        while (ReadFile(hSerial, trash, sizeof(trash), &trashRead, NULL) && trashRead > 0) {}
    }

    // Helper function to create temporary hStream to send small bytes and commands to rp2040
    TEMP_hStream open_temp_hStream(DWORD readInterval, DWORD readTotalConst, DWORD writeTotalConst, DWORD readTotalMult = 0UL) {
        TEMP_hStream temp_cred;
        temp_cred.lock = std::unique_lock<std::mutex>(streamMutex);
        temp_cred.target = hStream;
        temp_cred.openedTemp = false;

        if (temp_cred.target == INVALID_HANDLE_VALUE) {
            if (!rpConnected || rpPortName.empty()) return temp_cred;
            temp_cred.target = openAndConfigureSerial(rpPortName);
            if (temp_cred.target == INVALID_HANDLE_VALUE) return temp_cred;
            setSerialTimeouts(temp_cred.target, readInterval, readTotalConst, writeTotalConst, readTotalMult);
            temp_cred.openedTemp = true;
        }

        return temp_cred;
    }

    // Closes scream handle
    void closeStreamHandle() {
        std::lock_guard<std::mutex> lock(streamMutex);
        if (hStream != INVALID_HANDLE_VALUE) {
            CloseHandle(hStream);
            hStream = INVALID_HANDLE_VALUE;
        }
    }

public:
    double gains[2] = {0.0, 0.0};
    double offsets[2] = {0.0, 0.0};

    RPSerial(int baudRate, UIhandler& ui) : baudRate(baudRate), UI(ui) {
        UI.setSerial(this);
    }

    // Safe cleanup if serial is destroyed before UI
    ~RPSerial() {
        UI.setSerial(nullptr);
        closeStreamHandle();
    }

    // scans for rp2040
    void scanForRp(const std::atomic<bool>& isRunningRef) {
        while (!rpConnected && isRunningRef.load()) {
            const std::vector<std::string> ports = getCandidatePorts();
            if (ports.empty()) {
                std::cout << "[RPSerial] No matching VID_2E8A&PID_1697 ports found.\n";
            }

            for (const auto& portName : ports) {
                if (!isRunningRef.load()) return;

                HANDLE hSerial = openAndConfigureSerial(portName);
                if (hSerial == INVALID_HANDLE_VALUE) continue;

                // Give idle/suspended USB port + DTR line time to settle
                Sleep(50);

                // Stop any leftover stream if the previous PC session crashed
                setSerialTimeouts(hSerial, 50, 50, 50);
                sendCommand(hSerial, streamStopByte, 0);
                Sleep(25); // Let RP2040 process stop and clear any USB_PACKET_TIMEOUT_US

                drainRxBuffer(hSerial);

                // Send 5-byte Ping command (0x05, 0, 0, 0, 0) and read 4-byte Pong
                setSerialTimeouts(hSerial, 50, 200, 50);
                if (!sendCommand(hSerial, pingByte, 0)) {
                    std::cout << "[RPSerial] Ping WriteFile failed on " << portName
                              << " (GetLastError=" << GetLastError() << ")\n";
                } else {
                    uint8_t responseBuf[4] = {0};
                    if (readExact(hSerial, responseBuf, 4, 300)) {
                        if (responseBuf[0] == 0x01 && responseBuf[1] == 0x06 &&
                            responseBuf[2] == 0x09 && responseBuf[3] == 0x07) {
                            std::cout << "Detected RP2040 at " << portName << "\n";
                            rpPortName = portName;
                            rpConnected = true;
                            CloseHandle(hSerial);
                            return;
                        } else {
                            std::cout << "[RPSerial] Unexpected pong bytes on " << portName << ": "
                                      << std::hex << (int)responseBuf[0] << " " << (int)responseBuf[1] << " "
                                      << (int)responseBuf[2] << " " << (int)responseBuf[3] << std::dec << "\n";
                        }
                    } else {
                        std::cout << "[RPSerial] Ping timed out waiting for 4-byte pong on " << portName << "\n";
                    }
                }

                CloseHandle(hSerial);
            }

            for (int i = 0; i < 10 && isRunningRef.load(); ++i) {
                Sleep(100);
            }
        }
    }

    // checks whether the current RP2040 port is still active or not
    bool isConnected() {
        if (!rpConnected || rpPortName.empty()) {
            return false;
        }
        if (isPortPresent(rpPortName)) {
            return true;
        }
        rpConnected = false;
        rpPortName.clear();
        return false;
    }

    // Fetches the constants from the RP2040
    bool updateGainsAndOffsets() {
        if (!rpConnected || rpPortName.empty()) return false;

        HANDLE hSerial = openAndConfigureSerial(rpPortName);
        if (hSerial == INVALID_HANDLE_VALUE) return false;

        drainRxBuffer(hSerial);
        setSerialTimeouts(hSerial, 50, 250, 50);

        if (!sendCommand(hSerial, calibConstReqByte, 0)) {
            std::cout << "Error requesting RP2040 for gain and offset constants\n";
            CloseHandle(hSerial);
            return false;
        }

        uint8_t rxBuffer[32] = {0};
        bool ok = readExact(hSerial, rxBuffer, sizeof(rxBuffer), 400);
        CloseHandle(hSerial);

        if (ok) {
            std::memcpy(&gains[0],   &rxBuffer[0],  8);
            std::memcpy(&gains[1],   &rxBuffer[8],  8);
            std::memcpy(&offsets[0], &rxBuffer[16], 8);
            std::memcpy(&offsets[1], &rxBuffer[24], 8);

            std::cout << "Gains: [" << gains[0] << ", " << gains[1] << "]\n";
            std::cout << "Offsets: [" << offsets[0] << ", " << offsets[1] << "]\n";
            return true;
        }

        return false;
    }


    // Sets the mode to oscilloscope or voltmeter
    // mode -> 0 for oscilloscope, 1 for voltmeter
    bool setDeviceMode(int mode, bool drainBuffer = false) {
        if (!rpConnected || rpPortName.empty()) return false;

        std::lock_guard<std::mutex> lock(streamMutex);

        if (hStream != INVALID_HANDLE_VALUE) {
            CloseHandle(hStream);
            hStream = INVALID_HANDLE_VALUE;
        }

        hStream = openAndConfigureSerial(rpPortName);
        if (hStream == INVALID_HANDLE_VALUE) return false;

        if (drainBuffer) drainRxBuffer(hStream);
        setSerialTimeouts(hStream, MAXDWORD, 10, 50, MAXDWORD);

        uint8_t byteToSend;
        switch (mode) {
            case 0: byteToSend = oscilloscopeStreamByte; break;
            case 1: byteToSend = voltmeterStreamByte; break;
            default: byteToSend = 0x01;
        }

        bool ok = sendCommand(hStream, byteToSend, 0);

        if (ok) {
            UI.settings.device_mode = mode;
        } else {
            std::cout << "Error requesting RP2040 for ADC stream\n";
            CloseHandle(hStream);
            hStream = INVALID_HANDLE_VALUE;
            return false;
        }

        streamRXBuffer.clear();
        return true;
    }

    bool stopADCstream() {
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        bool ok = sendCommand(temp_hStream.target, streamStopByte, 0);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        return ok;
    }

    // informs the RP2040 about the desired time frame for the oscilloscope. 
    // The RP2040 will then adjust its min/max decimation factor accordingly.
    bool setTimeFrame(double timeFrame) {
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        double timeFrameUs = timeFrame * 1000.0f; // Convert ms to microseconds

        bool ok = sendCommand(temp_hStream.target, timeFrameSetByte, timeFrameUs);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        if(ok) UI.settings.screen_time_frame = timeFrame;
        return ok;
    }

    // Sets the signal preference for the oscilloscope. The RP2040 will then adjust its data processing accordingly.
    // pref -> true for peak detection, false for high-resolution mode
    bool setSignalPref(bool pref){
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        bool ok = sendCommand(temp_hStream.target, pref ? peakDetectionByte : oversamplingByte); // rp2040 expects 0x0B for peak detection, 0x0C for high-resolution mode
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        if(ok) UI.settings.signal_mode = pref;
        return ok;
    }

    // Sets oscilloscope mode to roll, trigger or record
    // 0 -> roll, 1 -> trigger, 2 -> record
    bool setOscilloscopeMode(int mode){
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        uint8_t byteToSend;

        switch(mode){
            case 0: byteToSend = ossRollByte; break;
            case 1: byteToSend = ossTriggerByte; break;
            case 2: byteToSend = ossRecordByte; break;
            default: byteToSend = ossRollByte;
        }

        bool ok = sendCommand(temp_hStream.target, byteToSend);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        if(ok) UI.settings.oscilloscope_mode = mode;
        return ok;
    }

    // Sets trigger edge in trigger mode to RISING or FALLING
    // true -> RISING, false -> FALLING
    bool setTriggerEdge(bool edge){
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        bool ok = sendCommand(temp_hStream.target, edge ? triggerRisingSetByte : triggerFallingSetByte);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        if(ok) UI.settings.is_trigger_edge_rising = edge;
        return ok;
    }

    // Sets trigger type to auto or manual
    // true -> auto, false -> manual
    bool setTriggerType(bool type){
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        bool ok = sendCommand(temp_hStream.target, type ? triggerAutoByte : triggerManualByte);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        if(ok) UI.settings.is_trigger_type_auto = type;
        return ok;
    }

    // Sets trigger threshold voltage for trigger mode
    bool setTriggerThreshold(double volt){
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        bool ok = sendCommand(temp_hStream.target, triggerThreshSetByte, volt);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        if(ok) UI.settings.trigger_threshold = volt;
        return ok;
    }

    // Requests RP2040 to send the high-resolution static data
    bool requestForStaticSamples(){
        TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
        if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

        bool ok = sendCommand(temp_hStream.target, staticSampleReqByte);
        if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
        return ok;
    }

    // Reads available data from RP2040. Intended to be called rapidly in a while loop
    void readADCChunkToSharedBuffer(bool& modeChanged, uint8_t& newMode) {
        modeChanged = false;

        struct ParsedFrame {
            uint16_t header[USB_HEADER_WORDS];
            std::vector<uint16_t> payload;
        };

        std::vector<ParsedFrame> readyFrames;
        bool needSleep = false;

        {
            std::lock_guard<std::mutex> lock(streamMutex);

            if (hStream == INVALID_HANDLE_VALUE) {
                needSleep = true;
            } else {
                uint8_t tempBuf[8192];
                DWORD bytesRead = 0;

                if (!ReadFile(hStream, tempBuf, sizeof(tempBuf), &bytesRead, NULL)) {
                    needSleep = true;
                } else {
                    if (bytesRead > 0) {
                        streamRXBuffer.insert(streamRXBuffer.end(), tempBuf, tempBuf + bytesRead);
                    }

                    while (streamRXBuffer.size() > USB_HEADER_WORDS * sizeof(uint16_t)) {
                        // Check for little-endian 5000 (0x1388 -> 0x88, 0x13)
                        if (streamRXBuffer[0] != 0x88 || streamRXBuffer[1] != 0x13) {
                            streamRXBuffer.erase(streamRXBuffer.begin()); // Not aligned to a frame boundary; drop 1 byte and keep scanning
                            continue;
                        }

                        uint16_t header_data[USB_HEADER_WORDS]; // Contains the header data
                        memcpy(header_data, streamRXBuffer.data(), sizeof(header_data));

                        const uint32_t data_words = static_cast<uint32_t>(header_data[6]) | (static_cast<uint32_t>(header_data[7]) << 16);
                        const size_t USB_DATA_WORDS = data_words;
                        const size_t USB_FRAME_WORDS = USB_HEADER_WORDS + USB_DATA_WORDS;
                        const size_t USB_FRAME_BYTES = USB_FRAME_WORDS * sizeof(uint16_t);

                        // handle corrupted data 
                        if (USB_DATA_WORDS == 0) {
                            streamRXBuffer.erase(streamRXBuffer.begin());
                            continue;
                        }
                        if (streamRXBuffer.size() < USB_FRAME_BYTES) break; // Full frame not arrived yet

                        ParsedFrame frame;
                        memcpy(frame.header, header_data, sizeof(header_data));
                        frame.payload.resize(USB_DATA_WORDS);
                        std::memcpy(
                            frame.payload.data(),
                            streamRXBuffer.data() + USB_HEADER_WORDS * sizeof(uint16_t),
                            USB_DATA_WORDS * sizeof(uint16_t)
                        );
                        readyFrames.push_back(std::move(frame));

                        streamRXBuffer.erase(streamRXBuffer.begin(), streamRXBuffer.begin() + USB_FRAME_BYTES);
                    }
                }
            }
        }

        if (needSleep) {
            Sleep(10);
            return;
        }

        for (auto& frame : readyFrames) {
            const uint16_t* header_data = frame.header;
            const std::vector<uint16_t>& payload_elements = frame.payload;
            const size_t USB_DATA_WORDS = payload_elements.size();

            current_voltage_mode = header_data[1];

            // retrive signal analytics
            float period_us = 0.0f;
            duty_cycle = 0.0f;
            memcpy(&period_us,  &header_data[2], sizeof(float));
            memcpy(&duty_cycle, &header_data[4], sizeof(float));
            period_ms = period_us / 1000.0f;
            frequency = 1000.0f / period_ms;

            bool is_trigger_frame_start = header_data[8];
            bool is_static_data = header_data[9];

            uint32_t latest_sample_idx_in_static_data;
            memcpy(&latest_sample_idx_in_static_data, &header_data[10], sizeof(uint32_t));

            bool samples_in_pair = header_data[13];
            uint32_t sampling_rate;
            memcpy(&sampling_rate, &header_data[14], sizeof(uint32_t));

            if (prev_voltage_mode != current_voltage_mode || is_first_voltage_mode) {
                newMode = current_voltage_mode;
                modeChanged = true;
                is_first_voltage_mode = false;
            }

            double gain = gains[current_voltage_mode];
            double offset = offsets[current_voltage_mode];

            printf("Received %zu voltage points. \n", USB_DATA_WORDS);

            if (UI.settings.device_mode == 0) {
                if (!is_static_data) {
                    // ----------- LIVE DATA LOGIC -----------

                    // stores the actual input voltages
                    // store double the given data if given samples are not in pair to keep up with the 2 sample per x-value constraint of UI
                    std::vector<float> voltArray;
                    voltArray.reserve(USB_DATA_WORDS * (samples_in_pair ? 1 : 2));

                    if(UI.settings.screen_time_frame >= 0.5f){
                        for (int i = 0; i < USB_DATA_WORDS; i++) {
                            float volt = static_cast<float>((payload_elements[i] * gain + offset));
                            voltArray.push_back(volt);
                            if (!samples_in_pair) voltArray.push_back(volt); // Push twice if RP2040 is sending single-data to align with UI constraints
                        } 
                    } else {
                        // When time frame < 0.5ms, the rp2040 send the data of whole 0.5ms regardless of the time frame
                        // We only the take teh first required amount of samples to fill the time-frame of the graph requested by the user
                        // NO NEED TO TAKE ACTION FOR PAIR-SAMPLE DATA AS SAMPLES HERE WILL ALWAYS BE IN SINGLE-SAMPLE FORMAT

                        double timeFraction = static_cast<double>(UI.settings.screen_time_frame) / 2.0;
                        double spanPairs = USB_DATA_WORDS * timeFraction; // Number of unique input samples in the requested time frame

                        for (size_t k = 0; k < USB_DATA_WORDS; k++) {
                            // Map output index k [0 .. USB_DATA_WORDS-1] onto input pair index [0 .. spanPairs)
                            double pos = (static_cast<double>(k) / USB_DATA_WORDS) * spanPairs;
                            size_t idx0 = static_cast<size_t>(pos);
                            if (idx0 >= USB_DATA_WORDS - 1) {
                                idx0 = USB_DATA_WORDS - 1;
                            }
                            size_t idx1 = (idx0 + 1 < USB_DATA_WORDS) ? (idx0 + 1) : (USB_DATA_WORDS - 1);
                            double frac = pos - idx0;

                            double adc0 = static_cast<double>(payload_elements[idx0]);
                            double adc1 = static_cast<double>(payload_elements[idx1]);

                            double adcInterp = adc0 + frac * (adc1 - adc0);
                            float y = static_cast<float>(adcInterp * gain + offset);

                            // Push twice to preserve the UI's expected pair format
                            voltArray.push_back(y);
                            voltArray.push_back(y);
                        }
                    }

                    if (UI.settings.oscilloscope_mode == 1) {
                        // -------------- TRIGGER MODE LOGIC --------------

                        if (is_trigger_frame_start) {
                            voltArray_trigger_elements_written = 0; // Start fresh at index 0
                        }

                        // Ignore orphan continuation packets if we haven't seen a frame start yet
                        if (is_trigger_frame_start || voltArray_trigger_elements_written > 0) {
                            size_t spaceLeft = (voltArray_trigger_elements_written < 2000)
                                ? (2000 - voltArray_trigger_elements_written)
                                : 0;
                            size_t toCopy = (voltArray.size() < spaceLeft) ? voltArray.size() : spaceLeft;

                            if (toCopy > 0) {
                                memcpy(&voltArray_trigger[voltArray_trigger_elements_written], voltArray.data(), toCopy * sizeof(float));
                                voltArray_trigger_elements_written += toCopy;
                            }

                            if (voltArray_trigger_elements_written >= 2000) {
                                UI.shareNewFrame(voltArray_trigger, 2000);
                                voltArray_trigger_elements_written = 0;
                            }
                        }
                    } else if (UI.settings.oscilloscope_mode == 0) {
                        // -------------- ROLL MODE LOGIC --------------

                        voltArray_trigger_elements_written = 0;
                        UI.shareNewFrame(voltArray.data(), voltArray.size());   

                        #if DEBUG_MODE
                            printf("Latest Live Min/Max: %.2f, %.2f \n", voltArray[voltArray.size() - 2], voltArray[voltArray.size() - 1]);   // Print the latest min/max      
                        #endif        
                    }
                } else {
                    // ----------- STATIC DATA LOGIC -----------

                    for (size_t i = 0; i < USB_DATA_WORDS && i < STATIC_DATA_MAX_LEN; i++) {
                        static_samples_data[i] = static_cast<float>(payload_elements[i] * gain + offset);
                    }

                    uint16_t batch_size = header_data[12];
                    if (batch_size == 0) batch_size = 1;

                    if (latest_sample_idx_in_static_data < STATIC_DATA_MAX_LEN &&
                        latest_sample_idx_in_static_data < USB_DATA_WORDS) {

                        uint32_t start_idx = (latest_sample_idx_in_static_data + 1 >= batch_size)
                            ? (latest_sample_idx_in_static_data + 1 - batch_size)
                            : 0;

                        if(UI.settings.signal_mode == 1){
                            float min_val = static_samples_data[start_idx];
                            float max_val = min_val;
                            for (uint32_t i = start_idx; i <= latest_sample_idx_in_static_data; i++) {
                                if (static_samples_data[i] > max_val) max_val = static_samples_data[i];
                                if (static_samples_data[i] < min_val) min_val = static_samples_data[i];
                            }

                            #if DEBUG_MODE
                                printf("Min/Max in static data (idx %u..%u, count=%u): %.2f, %.2f V\n",
                                    start_idx,
                                    latest_sample_idx_in_static_data,
                                    latest_sample_idx_in_static_data - start_idx + 1,
                                    min_val,
                                    max_val);
                            #endif
                        } else {
                            double total = 0;
                            for (uint32_t i = start_idx; i <= latest_sample_idx_in_static_data; i++) {
                                total += static_samples_data[i];
                            }

                            float avg = total / (latest_sample_idx_in_static_data - start_idx + 1);

                            #if DEBUG_MODE
                                printf("Min/Max in static data (idx %u..%u, count=%u): %.3f, %.3f V\n",
                                    start_idx,
                                    latest_sample_idx_in_static_data,
                                    latest_sample_idx_in_static_data - start_idx + 1,
                                    avg,
                                    avg);
                            #endif
                        }
                    }
                }
            } else {
                // ----------- VOLTMETER MODE LOGIC -----------

                uint16_t adc = payload_elements[0];
                float voltage = static_cast<float>((adc * gain + offset));

                #if DEBUG_MODE
                    printf("Average voltage: %.2f\n", voltage);
                #endif

                std::ostringstream jsMessage;
                jsMessage << "voltmeterReading:" << voltage;
                UI.sendMessageToJS(jsMessage.str()); // send data to UI
            }

            // Update Signal analytics every 100ms in the UI
            auto now = std::chrono::steady_clock::now();
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_analytics_update_time).count();
            if (elapsedMs >= 100) {
                last_analytics_update_time = now;
                std::ostringstream jsMessage;
                jsMessage << "signalAnalytics:"
                          << frequency << ","
                          << period_ms << ","
                          << duty_cycle;
                UI.sendMessageToJS(jsMessage.str());
            }

            prev_voltage_mode = current_voltage_mode;
        }
    }
};