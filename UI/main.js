import { changeConnState, changeVoltageMode, togglePlayPauseBtnActivation, handlePlayPauseBtnClick, updateSignalAnalytics, updateVoltmeterReading, navigateToPage, changeSignalPref, manipulatePlayPauseButtonState, changeOscilloscopeMode, getCurrentSignalAnalytics } from "/DOMelementFuncs.js";
import { appendGraphData, startGraph } from "./graph.js";
import { elements } from "./graphSettingsHandler.js";

let sharedFloatView = null;
let currentPage = "oscilloscope";

// 30 FPS render throttle state (coalesces contiguous shared-buffer slices)
const TARGET_FRAME_MS = 30; // ~30 FPS on 60Hz VSync (30ms avoids 33.3ms VSync jitter dropping to 20 FPS)
let pendingSlices = [];
let pendingTotalSamples = 0;
let lastRenderTime = 0;

let freq, periodMS, dutyCycle; // Signal analytics variables

function enqueueSyncSlice(start, count) {
    if (!sharedFloatView || count <= 0) return;

    // Safety guard: if the window was minimized (rAF paused) and C++ is about to wrap/overwrite
    // the 280k shared buffer, drop stale unseen slices so we never read overwritten memory.
    if (pendingTotalSamples + count > sharedFloatView.length) {
        pendingSlices = [];
        pendingTotalSamples = 0;
    }

    const last = pendingSlices[pendingSlices.length - 1];
    if (last && last.start + last.count === start) {
        // Contiguous in sharedFloatView -> merge into one slice without losing any samples
        last.count += count;
    } else {
        // First slice or C++ wrapped back to index 0
        pendingSlices.push({ start, count });
    }
    pendingTotalSamples += count;
}

function clearPendingSlices() {
    pendingSlices = [];
    pendingTotalSamples = 0;
}

function renderLoop(now) {
    requestAnimationFrame(renderLoop);

    if (pendingSlices.length === 0 || (now - lastRenderTime) < TARGET_FRAME_MS) {
        return;
    }

    lastRenderTime = now;

    const slices = pendingSlices;
    pendingSlices = [];
    pendingTotalSamples = 0;

    for (let i = 0; i < slices.length; i++) {
        appendGraphData(sharedFloatView, slices[i].start, slices[i].count);
    }
}

requestAnimationFrame(renderLoop);

// Capture the memory when C++ posts it after the handshake
window.chrome.webview.addEventListener('sharedbufferreceived', (e) => {
    const rawBuffer = e.getBuffer();
    sharedFloatView = new Float32Array(rawBuffer);
    clearPendingSlices();
    console.log(`Oscilloscope buffer linked. Capacity: ${sharedFloatView.length} samples.`);
});

// Process incoming sync notifications
window.chrome.webview.addEventListener('message', (e) => {
    if (typeof e.data === "string") {
        const strParts = e.data.split(":");
        const cmdType = strParts[0];
        
        if (cmdType == "sync" && sharedFloatView){
            const startIndex = parseInt(strParts[1], 10);
            const amount = parseInt(strParts[2], 10);
            if (Number.isFinite(startIndex) && Number.isFinite(amount) && amount > 0) {
                enqueueSyncSlice(startIndex, amount); // Queue/merge; renderLoop flushes at ~30 FPS
            }
        } else if (cmdType == "connState"){
            changeConnState(strParts[1] == "true" ? true : false);
            togglePlayPauseBtnActivation(strParts[1] == "true" ? true : false);
            handlePlayPauseBtnClick(); // simulate a click to auto play mode when connection is established
        } else if (cmdType == "mode"){
            changeVoltageMode(strParts[1]);
        } else if(cmdType == "signalAnalytics"){
            [freq, periodMS, dutyCycle] = strParts[1].split(",");
            updateSignalAnalytics(null, null, null, freq, periodMS, dutyCycle);
        } else if (cmdType == "voltmeterReading"){
            const val = Number(strParts[1]);
            const voltage = Number.isFinite(val) ? val.toFixed(2) : '0.00';

            updateVoltmeterReading(voltage);
        }
    }
});

// Inform C++ that DOM and listeners are initialized
window.addEventListener('DOMContentLoaded', () => {
    window.chrome.webview.postMessage("ready:dom");
});

// ---------------------- BUTTON CLICK EVENTS ----------------------

// Add event listeners for page navigation buttons
document.querySelector("#modeOss").addEventListener('click', () => {
    currentPage = "oscilloscope";
    clearPendingSlices();
    navigateToPage(currentPage);
    window.chrome.webview.postMessage("mode:oscilloscope");
    manipulatePlayPauseButtonState(true);
    startGraph();
});
document.querySelector("#modeVolt").addEventListener('click', () => {
    currentPage = "voltmeter";
    clearPendingSlices();
    navigateToPage(currentPage);
    window.chrome.webview.postMessage("mode:voltmeter");
    manipulatePlayPauseButtonState(true);
});
document.querySelector('#modeGenerator').addEventListener('click', () => {
    currentPage = "generator";
    clearPendingSlices();
    navigateToPage(currentPage);
    window.chrome.webview.postMessage("mode:generator");
    manipulatePlayPauseButtonState(true);
});

// Add event listeners for signal preference buttons
document.querySelector("#modeHiRes").addEventListener('click', () => {
    changeSignalPref("hiRes");
    window.chrome.webview.postMessage("signalPref:hiRes");
});
document.querySelector("#modePeak").addEventListener('click', () => {
    changeSignalPref("peak");
    window.chrome.webview.postMessage("signalPref:peak");
});

// Add event listeners for oscilloscope mode buttons
document.querySelector("#modeRoll").addEventListener('click', () => {
    changeOscilloscopeMode("roll");
    window.chrome.webview.postMessage("oscilloscopeMode:roll");
});
document.querySelector("#modeTrig").addEventListener('click', () => {
    changeOscilloscopeMode("trigger");
    window.chrome.webview.postMessage("oscilloscopeMode:trigger");
});
document.querySelector("#modeRecord").addEventListener('click', () => {
    changeOscilloscopeMode("record");
    window.chrome.webview.postMessage("oscilloscopeMode:record");
});

// Auto center button
document.querySelector(".auto-center-button").addEventListener('click', () => {
    const signalAnalytics = getCurrentSignalAnalytics();
    const centerVolatge = ((Number(signalAnalytics.Vmax) + Number(signalAnalytics.Vmin)) / 2).toFixed(3);
    const voltageRange = ((signalAnalytics.Vpp * 1.4)/2).toFixed(3); // Add 40% margin to the range

    document.querySelector("#voltRangeValue").valueAsNumber = voltageRange * elements[0].currentScale;
    document.querySelector("#voltOffsetValue").valueAsNumber = centerVolatge * elements[1].currentScale;
});