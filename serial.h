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

#pragma comment(lib, "setupapi.lib")

constexpr uint16_t SCREEN_POINTS_CAP = 2000;

class RPSerial {
private:
    int baudRate;
    UIhandler& UI;

    // RP2040 commands
    uint8_t oscilloscopeStreamByte = 0x01;
    uint8_t voltmeterStreamByte = 0x02;
    uint8_t streamStopByte = 0x03;
    uint8_t calibConstReqByte = 0x04;
    uint8_t pingByte = 0x05;
    uint8_t timeFrameSetByte = 0x06;

    uint8_t peakDetectionByte = 0x0B;
    uint8_t oversamplingByte = 0x0C;

    uint8_t ossRollByte = 0x0D;
    uint8_t ossTriggerByte = 0x0E;
    uint8_t ossRecordByte = 0x0F;

    uint8_t triggerRisingSetByte = 0x10;
    uint8_t triggerFallingSetByte = 0x11;
    uint8_t triggerAutoByte = 0x12;
    uint8_t triggerManualByte = 0x13;
    uint8_t triggerThreshSetByte = 0x14;

    // RP2040 states and ports
    bool rpConnected = false;
    std::string rpPortName;

    HANDLE hStream = INVALID_HANDLE_VALUE; // Persistent handle for streaming
    std::vector<uint8_t> streamRXBuffer;   // Buffer to stitch fragmented USB packets

    uint8_t prevVoltageMode; // to keep track of voltage mode change
    bool isFirstMode = true; // becomes false when the initial voltage mode data is sent to the UI

    std::vector<float> residueSamples;

    std::chrono::steady_clock::time_point last_analytics_update_time; // last time when JS was notified about signal analytics

    float min_volt, max_volt, period_ms, duty_cycle,  frequency, vpp; // signal analytics variables

    float voltArray_trigger[SCREEN_POINTS_CAP]; // stores the actual input voltages in TRIGGER mode for a complete single frame
    uint16_t voltArray_trigger_elements_written = 0; // number of elements written to voltArray_trigger

    uint8_t voltageMode = 0; // current rp2040 voltage mode 

    struct TEMP_hStream{
        HANDLE target;
        bool openedTemp;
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
    TEMP_hStream open_temp_hStream(DWORD readInterval, DWORD readTotalConst, DWORD writeTotalConst, DWORD readTotalMult = 0UL){
        TEMP_hStream temp_cred;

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

        if (hStream != INVALID_HANDLE_VALUE) {
            CloseHandle(hStream);
            hStream = INVALID_HANDLE_VALUE;
        }

        hStream = openAndConfigureSerial(rpPortName);
        if (hStream == INVALID_HANDLE_VALUE) return false;

        if(drainBuffer) drainRxBuffer(hStream);
        setSerialTimeouts(hStream, MAXDWORD, 10, 50, MAXDWORD);

        uint8_t byteToSend;
        switch(mode){
            case 0: byteToSend = oscilloscopeStreamByte; break;
            case 1: byteToSend = voltmeterStreamByte; break;
            default: byteToSend = 0x01;
        }

        bool ok = sendCommand(hStream, byteToSend, 0);

        if(ok){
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

    bool stopADCstream(){
        if (!rpConnected || rpPortName.empty()) return false;

        if (hStream != INVALID_HANDLE_VALUE) {
            CloseHandle(hStream);
            hStream = INVALID_HANDLE_VALUE;
        }

        hStream = openAndConfigureSerial(rpPortName);
        if (hStream == INVALID_HANDLE_VALUE) return false;

        drainRxBuffer(hStream);
        setSerialTimeouts(hStream, MAXDWORD, 10, 50, MAXDWORD);

        bool ok = sendCommand(hStream, streamStopByte, 0);

        if(!ok){
            std::cout << "Error requesting RP2040 for ADC stream\n";
            CloseHandle(hStream);
            hStream = INVALID_HANDLE_VALUE;
            return false;
        }

        streamRXBuffer.clear();
        return true; 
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

    const size_t USB_HEADER_WORDS = 7; // [0]=0x1388, [1]=voltageMode, [2&3]=time period, [4&5]=duty cycle, [6]=number of data words

    // Reads available data from RP2040. Intended to be called rapidly in a while loop
    void readADCChunkToSharedBuffer(bool& modeChanged, uint8_t& newMode) {
        modeChanged = false;

        if (hStream == INVALID_HANDLE_VALUE) {
            Sleep(10);
            return;
        }

        uint8_t tempBuf[8192];
        DWORD bytesRead = 0;

        if (!ReadFile(hStream, tempBuf, sizeof(tempBuf), &bytesRead, NULL)) {
            Sleep(10); // Avoid spinning on error before serialThread detects disconnect
            return;
        }
        if (bytesRead > 0) {
            streamRXBuffer.insert(streamRXBuffer.end(), tempBuf, tempBuf + bytesRead);
        }

        while (streamRXBuffer.size() > USB_HEADER_WORDS * sizeof(uint16_t)) {
            // Check for little-endian 5000 (0x1388 -> 0x88, 0x13)
            if (streamRXBuffer[0] != 0x88 || streamRXBuffer[1] != 0x13) {
                // Not aligned to a frame boundary; drop 1 byte and keep scanning
                streamRXBuffer.erase(streamRXBuffer.begin());
                continue;
            }

            const size_t USB_DATA_WORDS = streamRXBuffer[12] | (streamRXBuffer[13] << 8);
            const size_t USB_FRAME_WORDS = USB_HEADER_WORDS + USB_DATA_WORDS;
            const size_t USB_FRAME_BYTES = USB_FRAME_WORDS * sizeof(uint16_t);

            voltageMode = streamRXBuffer[2];
            bool is_trigger_frame_start = ((streamRXBuffer[3] & 0x01) != 0) && (UI.settings.oscilloscope_mode == 1); // Only consider frame start if in trigger mode

            // handle corrupted data 
            if (voltageMode > 1 || USB_DATA_WORDS == 0) {
                streamRXBuffer.erase(streamRXBuffer.begin());
                continue;
            }

            if (streamRXBuffer.size() < USB_FRAME_BYTES) {
                // Full frame hasn't arrived yet; keep bytes in streamRXBuffer and return to wait for next ReadFile
                break;
            }

            // detect voltage mode changes
            if (prevVoltageMode != voltageMode || isFirstMode) {
                newMode = voltageMode;
                modeChanged = true;
                isFirstMode = false;
            }

            // fetch correct gains and offsets
            double gain = gains[voltageMode]; 
            double offset = offsets[voltageMode];

            // retrive signal analytics
            float period_us  = 0.0f;
            duty_cycle = 0.0f;
            memcpy(&period_us,  &streamRXBuffer[4],  sizeof(float));
            memcpy(&duty_cycle, &streamRXBuffer[8], sizeof(float));
            period_ms = period_us / 1000.0f;
            frequency = 1000.0f / period_ms;

            if(UI.settings.device_mode == 0){
                // Copy safely into aligned uint16_t vector
                std::vector<uint16_t> packet(USB_FRAME_WORDS);
                std::memcpy(packet.data(), streamRXBuffer.data(), USB_FRAME_BYTES);

                std::vector<float> voltArray; // stores the actual input voltages 
                voltArray.reserve(USB_DATA_WORDS); // number of voltage points (two consicutive data are min/max pairs)

                if(UI.settings.screen_time_frame >= 0.5f){
                    for (int i = USB_HEADER_WORDS; i < USB_FRAME_WORDS; i++) {
                        float volt = static_cast<float>((packet[i] * gain + offset));
                        voltArray.push_back(volt);
                    }
                } else { // When graph time fram is < 0.5ms, the rp2040 still sends data of 0.5ms (2000 total points, pairs repeated). We need to cut it down to take the first required number of data and share it with UI.
                    const size_t numPairs = USB_DATA_WORDS / 2; // 1000 unique samples in 2ms

                    // Clamp timeFrame to a sensible minimum (e.g. at least 1 sample interval = 0.002ms)
                    double timeFraction = std::clamp(static_cast<double>(UI.settings.screen_time_frame) / 2.0, 0.001, 1.0);
                    double spanPairs = numPairs * timeFraction; // Number of unique input samples in the requested time frame

                    for (size_t k = 0; k < numPairs; k++) {
                        // Map output index k [0 .. numPairs-1] onto input pair index [0 .. spanPairs)
                        double pos = (static_cast<double>(k) / numPairs) * spanPairs;
                        size_t idx0 = static_cast<size_t>(pos);
                        if (idx0 >= numPairs - 1) {
                            idx0 = numPairs - 1;
                        }
                        size_t idx1 = (idx0 + 1 < numPairs) ? (idx0 + 1) : (numPairs - 1);
                        double frac = pos - idx0;

                        // Each unique sample occupies 2 words in packet (repeated pairs)
                        double adc0 = static_cast<double>(packet[USB_HEADER_WORDS + idx0 * 2]);
                        double adc1 = static_cast<double>(packet[USB_HEADER_WORDS + idx1 * 2]);

                        double adcInterp = adc0 + frac * (adc1 - adc0);
                        float y = static_cast<float>(adcInterp * gain + offset);

                        // Push twice to preserve the UI's expected pair format
                        voltArray.push_back(y);
                        voltArray.push_back(y);
                    }
                }

                //printf("Received %zu voltage points.\n", USB_FRAME_WORDS-3);

                if (UI.settings.oscilloscope_mode == 1) { // Trigger mode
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
                            std::memcpy(&voltArray_trigger[voltArray_trigger_elements_written], voltArray.data(), toCopy * sizeof(float));
                            voltArray_trigger_elements_written += toCopy;
                        }

                        if (voltArray_trigger_elements_written >= 2000) {
                            UI.shareNewFrame(voltArray_trigger, 2000);
                            voltArray_trigger_elements_written = 0;
                        }
                    }
                } else if (UI.settings.oscilloscope_mode == 0) { // Roll mode
                    voltArray_trigger_elements_written = 0;
                    UI.shareNewFrame(voltArray.data(), voltArray.size());
                }
                
            } else {
                uint16_t adc = streamRXBuffer[14] | (streamRXBuffer[15] << 8);
                float voltage = static_cast<float>((adc * gain + offset));
                printf("Average voltage: %.2f\n", voltage);

                std::ostringstream jsMessage;
                jsMessage << "voltmeterReading:" << voltage;
                UI.sendMessageToJS(jsMessage.str()); // send data to UI
            }


            auto now = std::chrono::steady_clock::now();
            auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_analytics_update_time).count();
            if (elapsedMs >= 100) { // update as 10Hz
                last_analytics_update_time = now;
                std::ostringstream jsMessage;
                jsMessage << "signalAnalytics:"
                          << frequency << ","
                          << period_ms << ","
                          << duty_cycle;

                UI.sendMessageToJS(jsMessage.str());
            }

            

            streamRXBuffer.erase(streamRXBuffer.begin(), streamRXBuffer.begin() + USB_FRAME_BYTES); // Remove consumed frame from RX buffer
            prevVoltageMode = voltageMode;
        }

    }
};