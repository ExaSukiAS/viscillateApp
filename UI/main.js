import { changeConnState, changeVoltageMode, togglePlayPauseBtnActivation, handlePlayPauseBtnClick, updateSignalAnalytics, updateVoltmeterReading, navigateToPage, changeSignalPref, manipulatePlayPauseButtonState, changeOscilloscopeMode, getCurrentSignalAnalytics } from "/DOMelementFuncs.js";
import { appendGraphData, startGraph, ONE_FRAME_POINTS } from "./graph.js";
import { elements } from "./graphSettingsHandler.js";

// shared buffers
let liveSamplesView = null;
let staticSamplesView = null;

let currentPage = "oscilloscope";

// 30 FPS render throttle state (coalesces contiguous shared-buffer slices)
const TARGET_FRAME_MS = 30; // ~30 FPS on 60Hz VSync (30ms avoids 33.3ms VSync jitter dropping to 20 FPS)
let pendingSlices = [];
let pendingTotalSamples = 0;
let lastRenderTime = 0;

// variables for static sample buffer
export let staticBufferCenterIdx;
let staticBufferSampleCount;
let staticBufferSamplingRate;

let freq, periodMS, dutyCycle; // Signal analytics variables

let currentSignalMode = 0; // 1 -> peak detection mode, 0 -> Hi-Res mode

function enqueueLiveSyncSlice(start, count) {
    if (!liveSamplesView || count <= 0) return;

    // Safety guard: if the window was minimized (rAF paused) and C++ is about to wrap/overwrite
    // the 280k shared buffer, drop stale unseen slices so we never read overwritten memory.
    if (pendingTotalSamples + count > liveSamplesView.length) {
        pendingSlices = [];
        pendingTotalSamples = 0;
    }

    const last = pendingSlices[pendingSlices.length - 1];
    if (last && last.start + last.count === start) {
        // Contiguous in liveSamplesView -> merge into one slice without losing any samples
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
        appendGraphData(liveSamplesView, slices[i].start, slices[i].count);
    }
}

requestAnimationFrame(renderLoop);

// Capture the memory when C++ posts it after the handshake
window.chrome.webview.addEventListener('sharedbufferreceived', (e) => {
    const rawBuffer = e.getBuffer();
    const bufferType = e.additionalData?.bufferType;
    if (bufferType === "live") {
        liveSamplesView = new Float32Array(rawBuffer);
        clearPendingSlices();
        console.log(`Live buffer linked. Capacity: ${liveSamplesView.length} samples.`);
    } else if (bufferType === "static") {
        staticSamplesView = new Float32Array(rawBuffer);
        console.log(`Static buffer linked. Capacity: ${staticSamplesView.length} samples.`);
    }
});

// Handles static data
export function updateGraphBasedOnStaticData(centerIdx, timeFrame) {
    if (
        !staticSamplesView ||
        !Number.isFinite(centerIdx) ||
        !Number.isFinite(staticBufferSamplingRate) ||
        staticBufferSamplingRate <= 0 ||
        !Number.isFinite(timeFrame) ||
        timeFrame <= 0
    ) {
        return;
    }

    const maxSamples = Math.min(
        staticBufferSampleCount ?? staticSamplesView.length,
        staticSamplesView.length
    );
    if (maxSamples <= 0) return;

    const totalSamplesInTimeFrame = Math.max(1, Math.round(staticBufferSamplingRate * (timeFrame / 1000)));

    const rawStart = Math.round(centerIdx - totalSamplesInTimeFrame / 2);
    const startIdx = Math.max(0, rawStart);
    const endIdx = Math.min(maxSamples, rawStart + totalSamplesInTimeFrame);

    if (startIdx >= endIdx) return;

    const decimatedData = new Float32Array(ONE_FRAME_POINTS);
    let dstIdx = 0;

    if(timeFrame >= 0.5){
        const numPoints = Math.floor(ONE_FRAME_POINTS / 2);
        if (numPoints <= 0) return;
        const step = Math.max(1, totalSamplesInTimeFrame / numPoints); // Fractional step ensures the full timeFrame is covered without dropping tail samples
        if (currentSignalMode == 0) {
            // OVERSAMPLING DECIMATION
            for (let i = 0; i < numPoints; i++) {
                const bStart = startIdx + Math.floor(i * step);
                if (bStart >= endIdx) break;

                const bEnd = Math.min(endIdx, startIdx + Math.floor((i + 1) * step));
                const batchSize = bEnd - bStart;

                let sum = 0;
                for (let idx = bStart; idx < bEnd; idx++) {
                    sum += staticSamplesView[idx];
                }

                const avg = sum / batchSize;

                // Write same data twice to keep structure like min/max for graph
                decimatedData[dstIdx++] = avg;
                decimatedData[dstIdx++] = avg;
            }
        } else {
            // MIN/MAX DECIMATION
            for (let i = 0; i < numPoints; i++) {
                const bStart = startIdx + Math.floor(i * step);
                if (bStart >= endIdx) break;

                const bEnd = Math.min(endIdx, startIdx + Math.floor((i + 1) * step));

                let min = staticSamplesView[bStart];
                let max = min;

                for (let idx = bStart + 1; idx < bEnd; idx++) {
                    const v = staticSamplesView[idx];
                    if (v > max) max = v;
                    else if (v < min) min = v;
                }

                decimatedData[dstIdx++] = min;
                decimatedData[dstIdx++] = max;
            }
        }
    } else {
        const effectiveSamples = endIdx - startIdx;
        const effectiveTargetSamples = ONE_FRAME_POINTS / 2;
        for(let i = 0; i < effectiveTargetSamples; i++){
            let pos = i / effectiveTargetSamples * effectiveSamples;
            let idx0 = Math.trunc(pos);
            if (idx0 >= effectiveTargetSamples - 1) idx0 = effectiveTargetSamples - 1;
            let idx1 = (idx0 + 1 < effectiveTargetSamples) ? (idx0 + 1) : (effectiveTargetSamples - 1);
            let frac = pos - idx0;

            let volt0 = staticSamplesView[idx0];
            let volt1 = staticSamplesView[idx1];

            let voltInterp = volt0 + frac * (volt1 - volt0);

            // Push twice to preserve the UI's expected pair format
            decimatedData[dstIdx++] = voltInterp;
            decimatedData[dstIdx++] = voltInterp;
        }
    }

    appendGraphData(decimatedData, 0, dstIdx); // show the decimated data in graph
}

// Process incoming sync notifications
window.chrome.webview.addEventListener('message', (e) => {
    if (typeof e.data === "string") {
        const strParts = e.data.split(":");
        const cmdType = strParts[0];
        
        if (cmdType == "syncLive" && liveSamplesView){
            const startIndex = parseInt(strParts[1], 10);
            const amount = parseInt(strParts[2], 10);
            if (Number.isFinite(startIndex) && Number.isFinite(amount) && amount > 0) {
                enqueueLiveSyncSlice(startIndex, amount); // Queue/merge; renderLoop flushes at ~30 FPS
            }
        } else if (cmdType == "syncStatic" && staticSamplesView){
            let latestIdx = parseInt(strParts[1], 10);
            staticBufferSampleCount = parseInt(strParts[2], 10);
            staticBufferSamplingRate = parseInt(strParts[3], 10);
            console.log(`New static data received. Latest Idx: ${latestIdx}, Count: ${staticBufferSampleCount}, Sampling rate: ${staticBufferSamplingRate}`);

            const currentTimeFrame = elements[2].currentValue;
            staticBufferCenterIdx = latestIdx - (staticBufferSamplingRate * (currentTimeFrame / 1000)) * 0.5;
            updateGraphBasedOnStaticData(staticBufferCenterIdx, currentTimeFrame);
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
    currentSignalMode = 0;
    window.chrome.webview.postMessage("signalPref:hiRes");
});
document.querySelector("#modePeak").addEventListener('click', () => {
    changeSignalPref("peak");
    currentSignalMode = 1;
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