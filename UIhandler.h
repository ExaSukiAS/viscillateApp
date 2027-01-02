#pragma once

#include <windows.h>
#include <wrl.h>
#include <wil/com.h>
#include <WebView2.h>
#include <string>
#include <chrono>
#include <dwmapi.h>
#include <vector>
#include <sstream>
#include <iostream>
#include <atomic> 
#include "resource.h" 
#include <functional>
#include "debugging.h"

#pragma comment(lib, "dwmapi.lib")

class RPSerial;

using namespace Microsoft::WRL;
inline constexpr LPCWSTR appTitle = L"Viscillate";

class UIhandler {
private:
    RPSerial* serial = nullptr;

    HWND hWnd = nullptr;
    wil::com_ptr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
    wil::unique_couninitialize_call comInit;
    wil::com_ptr<ICoreWebView2Environment12> env12;
    wil::com_ptr<ICoreWebView2_17> webview17;

    struct SHARED_BUFFER{
        BYTE* buffer = nullptr; // shared memory buffer between C++ and JS
        wil::com_ptr<ICoreWebView2SharedBuffer> manager;
        size_t current_offset = 0;
        size_t max_samples; // max samples the shared memory buffer can hold
    };

    SHARED_BUFFER live_shared_buffer;
    SHARED_BUFFER static_shared_buffer;

    size_t current_sampling_rate; // Current ADC sampling rate

    // windows message queues for sending IPC messages to JS from outside main thread
    #define WM_SCOPE_SYNC_LIVE (WM_USER + 1)
    #define WM_SCOPE_SYNC_STATIC (WM_USER + 2)
    #define WM_SEND_JS_MSG (WM_USER + 3)

    static LRESULT CALLBACK StaticWndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
        UIhandler* pThis = nullptr;
        if (message == WM_NCCREATE) {
            CREATESTRUCT* pCreate = reinterpret_cast<CREATESTRUCT*>(lParam);
            pThis = reinterpret_cast<UIhandler*>(pCreate->lpCreateParams);
            SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pThis));
            pThis->hWnd = hWnd;
        } else {
            pThis = reinterpret_cast<UIhandler*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));
        }

        if (pThis) return pThis->WindowProc(hWnd, message, wParam, lParam);
        return DefWindowProcW(hWnd, message, wParam, lParam);
    }

    LRESULT WindowProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
            case WM_SIZE:
                if (controller != nullptr) {
                    RECT bounds;
                    GetClientRect(hWnd, &bounds);
                    controller->put_Bounds(bounds);
                }
                break;
            case WM_DESTROY:
                PostQuitMessage(0);
                break;
            case WM_SCOPE_SYNC_LIVE:
                if (webview) {
                    // Extract offset and count passed via wParam / lParam
                    size_t offset = static_cast<size_t>(wParam);
                    size_t count = static_cast<size_t>(lParam);
                    
                    std::wstring msg = L"syncLive:" + std::to_wstring(offset) + L":" + std::to_wstring(count); // send colon-saperated string
                    webview->PostWebMessageAsString(msg.c_str());
                }
                break;
            case WM_SCOPE_SYNC_STATIC:
                if (webview) {
                    // Extract offset and count passed via wParam / lParam
                    size_t latestIdx = static_cast<size_t>(wParam);
                    size_t count = static_cast<size_t>(lParam);
                    
                    std::wstring msg = L"syncStatic:" + std::to_wstring(latestIdx) + 
                                       L":" + std::to_wstring(count) + 
                                       L":" + std::to_wstring(current_sampling_rate); // send colon-saperated string
                    webview->PostWebMessageAsString(msg.c_str());
                }
                break;
            case WM_SEND_JS_MSG:
                if (webview && lParam) {
                    // Cast the pointer back to a wstring
                    std::wstring* msg = reinterpret_cast<std::wstring*>(lParam);
                    
                    // Send to JavaScript
                    webview->PostWebMessageAsString(msg->c_str());
                    
                    // Free the dynamically allocated memory
                    delete msg; 
                }
                break;
            default:
                return DefWindowProcW(hWnd, message, wParam, lParam);
        }
        return 0;
    }

    void setupLiveSharedBuffer() {
        if (!env12 || !webview17 || live_shared_buffer.buffer) return;

        UINT64 bufferSize = live_shared_buffer.max_samples * sizeof(float);
        if (SUCCEEDED(env12->CreateSharedBuffer(bufferSize, &live_shared_buffer.manager))) {
            live_shared_buffer.manager->get_Buffer(&live_shared_buffer.buffer);
            
            webview17->PostSharedBufferToScript(
                live_shared_buffer.manager.get(),
                COREWEBVIEW2_SHARED_BUFFER_ACCESS_READ_ONLY,
                L"{\"bufferType\":\"live\"}"
            );
        }
    }

    void setupStaticSharedBuffer() {
        if (!env12 || !webview17 || static_shared_buffer.buffer) return;

        UINT64 bufferSize = static_shared_buffer.max_samples * sizeof(float);
        if (SUCCEEDED(env12->CreateSharedBuffer(bufferSize, &static_shared_buffer.manager))) {
            static_shared_buffer.manager->get_Buffer(&static_shared_buffer.buffer);
            
            webview17->PostSharedBufferToScript(
                static_shared_buffer.manager.get(),
                COREWEBVIEW2_SHARED_BUFFER_ACCESS_READ_ONLY,
                L"{\"bufferType\":\"static\"}"
            );
        }
    }

    void InitializeWebView() {
        CreateCoreWebView2EnvironmentWithOptions(nullptr, nullptr, nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
                    environment = env;
                    env->QueryInterface(IID_PPV_ARGS(&env12));
                    
                    env->CreateCoreWebView2Controller(hWnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [this](HRESULT result, ICoreWebView2Controller* ctrl) -> HRESULT {
                            controller = ctrl;
                            controller->get_CoreWebView2(&webview);
                            webview->QueryInterface(IID_PPV_ARGS(&webview17));

                            RECT bounds;
                            GetClientRect(hWnd, &bounds);
                            controller->put_Bounds(bounds);

                            // Listen for messages from JavaScript
                            webview->add_WebMessageReceived(
                                Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                    [this](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                        wil::unique_cotaskmem_string message;
                                        if (SUCCEEDED(args->TryGetWebMessageAsString(&message)) && message) {
                                            handleJSIPCmsg(std::wstring(message.get()));
                                        }
                                        return S_OK;
                                    }).Get(), nullptr);

                            ComPtr<ICoreWebView2_3> webview3;
                            if (SUCCEEDED(webview.As(&webview3))) {
                                wchar_t exePath[MAX_PATH];
                                GetModuleFileNameW(NULL, exePath, MAX_PATH);
                                std::wstring path(exePath);
                                std::wstring UIFolder = path.substr(0, path.find_last_of(L"\\/")) + L"\\UI";

                                webview3->SetVirtualHostNameToFolderMapping(
                                    L"viscillate.local",
                                    UIFolder.c_str(),
                                    COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW
                                );

                                webview->Navigate(L"http://viscillate.local/index.html");
                            }
                            return S_OK;
                        }).Get());
                    return S_OK;
                }).Get());
                
        SetWindowTextW(hWnd, appTitle);
    }

    // splits a wide string into parts based on a delimiter
    std::vector<std::wstring> splitWstring(const std::wstring& str, wchar_t delimiter) {
        std::vector<std::wstring> tokens;
        size_t start = 0;
        size_t end = str.find(delimiter);

        while (end != std::wstring::npos) {
            tokens.push_back(str.substr(start, end - start));
            start = end + 1;
            end = str.find(delimiter, start);
        }

        // Add the remaining token
        tokens.push_back(str.substr(start));

        return tokens;
    }

    // handles incoming IPC messages from JS
    // DECLERATION AVAILABLE IN UIhandler.cpp
    void handleJSIPCmsg(std::wstring msg);

public:
    std::atomic<bool> isJSinitialized = false; // flag to indicate is javascript is initialized

    const uint16_t maxPointsPerGraphFrame = 2000; // max number of points on a single frame of the graph

    struct device_settings{
        volatile uint8_t device_mode = 0; // 0 -> oscilloscope, 1 -> voltmeter
        volatile bool signal_mode = 0; // 1 -> peak detection mode, 0 -> Hi-Res mode
        volatile uint8_t oscilloscope_mode = 0; // 0 -> roll mode, 1 -> trigger mode, 2 -> record mode
        volatile float screen_time_frame = 45; // display time frame in ms
        volatile bool is_trigger_edge_rising = 1; // 1 -> rising edge, 0 -> falling edge
        volatile bool is_trigger_type_auto = 1; // 1 -> auto, 0 -> manual
        volatile float trigger_threshold = 0; // trigger threshold voltage
    };
    device_settings settings; 

    UIhandler() {
        live_shared_buffer.max_samples = 280000;
        static_shared_buffer.max_samples = 3840000; // Can store upto 16 seconds of continuous data
    }

    void setSerial(RPSerial* s) {
        serial = s;
    }

    // launches the UI in webview2
    void launch() {
        comInit = wil::CoInitializeEx(COINIT_APARTMENTTHREADED);

        HINSTANCE hInstance = GetModuleHandle(nullptr);
        const wchar_t CLASS_NAME[] = L"ViscillateAppWindow";

        WNDCLASSEXW wcex = {};
        wcex.cbSize = sizeof(WNDCLASSEX);
        wcex.style = CS_HREDRAW | CS_VREDRAW;
        wcex.lpfnWndProc = UIhandler::StaticWndProc;
        wcex.hInstance = hInstance;
        wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wcex.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wcex.lpszClassName = CLASS_NAME;
        wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_APP_ICON));
        wcex.hIconSm = (HICON)LoadImage(hInstance, MAKEINTRESOURCE(IDI_APP_ICON), 
                                        IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), 
                                        GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
        RegisterClassExW(&wcex);

        hWnd = CreateWindowExW(
            0, CLASS_NAME, 
            L"Viscillate",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 1024, 768,
            nullptr, nullptr, hInstance, this 
        );

        if (!hWnd) return;

        // use dark mode title bar
        BOOL useDarkMode = TRUE;
        DwmSetWindowAttribute(hWnd, 20, &useDarkMode, sizeof(useDarkMode));

        ShowWindow(hWnd, SW_SHOW);
        UpdateWindow(hWnd);

        InitializeWebView();

        MSG msg = {};
        while (GetMessageW(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    // shares new data with JS using the live shared buffer
    // changes in buffer are done immedietly, but JS is notified about the change in a fixed interval to avoid overwhelming IPC calls
    void share_live_frame(const float* samples, size_t count) {
        if (!live_shared_buffer.buffer || !webview) return;

        size_t writeOffset = live_shared_buffer.current_offset;

        if (live_shared_buffer.current_offset + count > live_shared_buffer.max_samples) {
            live_shared_buffer.current_offset = 0; 
            writeOffset = 0;
        }

        size_t byteOffset = live_shared_buffer.current_offset * sizeof(float);
        memcpy(live_shared_buffer.buffer + byteOffset, samples, count * sizeof(float));
        live_shared_buffer.current_offset += count;

        PostMessageW(hWnd, WM_SCOPE_SYNC_LIVE, static_cast<WPARAM>(writeOffset), static_cast<LPARAM>(count)); 
    }

    void share_static_frame(const float* samples, uint32_t latest_sample_idx, size_t count){
        if (!static_shared_buffer.buffer || !webview) return;

        memcpy(static_shared_buffer.buffer, samples, count * sizeof(float));

        PostMessageW(hWnd, WM_SCOPE_SYNC_STATIC, static_cast<WPARAM>(latest_sample_idx), static_cast<LPARAM>(count)); 
    }

    // Sends a wide string to JavaScript
    void sendMessageToJS(const std::wstring& message) {
        if (!hWnd) return;
        
        std::wstring* msgPtr = new std::wstring(message); // Allocate string on the heap so it survives the cross-thread jump
        
        PostMessageW(hWnd, WM_SEND_JS_MSG, 0, reinterpret_cast<LPARAM>(msgPtr)); // Send it to the WindowProc queue to be processed on the UI thread
    }

    // Sends a standard UTF-8 string to JavaScript (auto-converts to wide string)
    void sendMessageToJS(const std::string& message) {
        if (message.empty() || !hWnd) return;
        
        // Convert std::string to std::wstring
        int size_needed = MultiByteToWideChar(CP_UTF8, 0, &message[0], (int)message.size(), NULL, 0);
        std::wstring wstr(size_needed, 0);
        MultiByteToWideChar(CP_UTF8, 0, &message[0], (int)message.size(), &wstr[0], size_needed);
        
        sendMessageToJS(wstr); // Pass to the wide-string version
    }

    void updateSamplingRate(uint32_t sampling_rate){
        current_sampling_rate = static_cast<size_t>(sampling_rate);
    }
};