let isGraphPlaying = true;

export function changeConnState(newState){
    const connIndicatorDiv = document.querySelector(".connectionIndicator");
    const connText = document.querySelector(".connectionText"); 
    const graphSettingsDiv = document.querySelector(".graphSettings");
    const voltageModeContainer = document.querySelector(".voltageModeContainer");
    const graphInfoContainer = document.querySelector(".graphInfo");

    if(newState == true){
        connIndicatorDiv.classList.add('connected');
        connText.textContent = 'Connected'; 
        graphSettingsDiv.classList.remove('inactive');
        voltageModeContainer.classList.remove('inactive');
        graphInfoContainer.classList.remove('inactive');
    } else {
        connIndicatorDiv.classList.remove('connected');
        connText.textContent = 'Disconnected'; 
        graphSettingsDiv.classList.add('inactive');
        voltageModeContainer.classList.add('inactive');
        graphInfoContainer.classList.add('inactive');
    }
}

export function changeVoltageMode(newMode){
    if(newMode == "0"){
        document.querySelector("#vMode50").classList.add('active');
        document.querySelector("#vMode20").classList.remove('active');
    } else if(newMode == "1"){
        document.querySelector("#vMode50").classList.remove('active');
        document.querySelector("#vMode20").classList.add('active');
    } 
}

let isPlaying = false;
export function handlePlayPauseBtnClick() {
    isPlaying = !isPlaying;
    const btnElement = document.querySelector('.playPauseBtn');
    if(isPlaying){
        btnElement.innerHTML = `
            <svg xmlns="http://www.w3.org/2000/svg" height="24px" viewBox="0 -960 960 960" width="24px" fill="#e3e3e3">
                <path d="M520-200v-560h240v560H520Zm-320 0v-560h240v560H200Zm400-80h80v-400h-80v400Zm-320 0h80v-400h-80v400Zm0-400v400-400Zm320 0v400-400Z"/>
            </svg>
            Pause`;
    } else {
        btnElement.innerHTML = `
            <svg xmlns="http://www.w3.org/2000/svg" height="24px" viewBox="0 -960 960 960" width="24px" fill="#e3e3e3">
                <path d="M320-200v-560l440 280-440 280Zm80-280Zm0 134 210-134-210-134v268Z" />
            </svg>
            Play`;
    }
    return isPlaying;
}

// Manipulates the state of play-pause button internally without any user click
export function manipulatePlayPauseButtonState(state){
    isPlaying = state;
    const btnElement = document.querySelector('.playPauseBtn');
    if(isPlaying){
        btnElement.innerHTML = `
            <svg xmlns="http://www.w3.org/2000/svg" height="24px" viewBox="0 -960 960 960" width="24px" fill="#e3e3e3">
                <path d="M520-200v-560h240v560H520Zm-320 0v-560h240v560H200Zm400-80h80v-400h-80v400Zm-320 0h80v-400h-80v400Zm0-400v400-400Zm320 0v400-400Z"/>
            </svg>
            Pause`;
    } else {
        btnElement.innerHTML = `
            <svg xmlns="http://www.w3.org/2000/svg" height="24px" viewBox="0 -960 960 960" width="24px" fill="#e3e3e3">
                <path d="M320-200v-560l440 280-440 280Zm80-280Zm0 134 210-134-210-134v268Z" />
            </svg>
            Play`;
    }
    return isPlaying;
}

export function togglePlayPauseBtnActivation(newState){
    const btnElement = document.querySelector('.playPauseBtn');
    if(newState){
        btnElement.classList.remove('inactive');
    } else {
        btnElement.classList.add('inactive');
    }
}

export function toggleSignalAnalyticsChanging(toggle){
    if(toggle){
        isGraphPlaying = true;
    } else {
        isGraphPlaying = false;
    }
}

const UNIT_SCALES = {
    voltage: {
        defaultIndex: 1, // 'V'
        units: [
            { factor: 1e-3, label: 'mV' },
            { factor: 1,    label: 'V'  },
        ],
    },
    frequency: {
        defaultIndex: 0, // 'Hz'
        units: [
            { factor: 1,   label: 'Hz'  },
            { factor: 1e3, label: 'kHz' },
        ],
    },
    time: {
        defaultIndex: 1, // 'ms'
        units: [
            { factor: 1e-6, label: 'µs' },
            { factor: 1e-3, label: 'ms' },
        ],
    },
};

function getDecimalPlaces(absScaled) {
    if (absScaled >= 100) return 1;
    if (absScaled >= 10)  return 2;
    return 3;
}

function formatSI(value, scaleConfig, { allowNegative = true } = {}) {
    const num = Number(value);
    if (!Number.isFinite(num) || (!allowNegative && num < 0)) {
        return '---';
    }

    const { units, defaultIndex } = scaleConfig;
    const absNum = Math.abs(num);

    // Zero or values smaller than 0.0005 of the smallest unit display as 0.000 in the base unit
    if (absNum === 0 || absNum < units[0].factor * 5e-4) {
        return `0.000 ${units[defaultIndex].label}`;
    }

    // Pick the largest matching unit
    let idx = 0;
    for (let i = units.length - 1; i >= 0; i--) {
        if (absNum >= units[i].factor) {
            idx = i;
            break;
        }
    }

    let scaled = num / units[idx].factor;
    let decimals = getDecimalPlaces(Math.abs(scaled));

    // Roll over to the next unit if rounding pushes the value to 1000 (e.g., 999.96 mV -> 1.000 V)
    if (Math.abs(Number(scaled.toFixed(decimals))) >= 1000 && idx < units.length - 1) {
        idx += 1;
        scaled = num / units[idx].factor;
        decimals = getDecimalPlaces(Math.abs(scaled));
    }

    return `${scaled.toFixed(decimals)} ${units[idx].label}`;
}

function formatDutyCycle(value) {
    const num = Number(value);
    if (!Number.isFinite(num) || num < 0) return '---';
    return `${num.toFixed(2)}%`;
}

let analyticsElements = null;
function getAnalyticsElements() {
    if (!analyticsElements) {
        analyticsElements = {
            vpp:    document.querySelector('#Vpp'),
            vmax:   document.querySelector('#Vmax'),
            vmin:   document.querySelector('#Vmin'),
            freq:   document.querySelector('#freq'),
            duty:   document.querySelector('#duty'),
            period: document.querySelector('#timePeriod'),
        };
    }
    return analyticsElements;
}

let Vmax_g, Vmin_g, Vpp_g, freq_g, periodMS_g, dutyCycle_g;
export function updateSignalAnalytics(Vmax, Vmin, Vpp, freq, periodMS, dutyCycle) {
    if (!isGraphPlaying) return;

    const el = getAnalyticsElements();

    if(Vpp != null){
         el.vpp.textContent = formatSI(Vpp, UNIT_SCALES.voltage, { allowNegative: false });
         Vpp_g = Vpp;
    }
    if(Vmax != null){
        el.vmax.textContent = formatSI(Vmax, UNIT_SCALES.voltage);
        Vmax_g = Vmax;
    }
    if(Vmin != null){
        el.vmin.textContent = formatSI(Vmin, UNIT_SCALES.voltage);
        Vmin_g = Vmin;
    }
    if(freq != null){
        el.freq.textContent = formatSI(freq, UNIT_SCALES.frequency, { allowNegative: false });
        freq_g = freq;
    }
    if(dutyCycle != null){
        el.duty.textContent = formatDutyCycle(dutyCycle);
        dutyCycle_g = dutyCycle;
    }
    if(periodMS != null) {
        const periodSeconds = Number(periodMS) / 1000;
        el.period.textContent = formatSI(periodSeconds, UNIT_SCALES.time, { allowNegative: false });
        periodMS_g = periodMS;
    }
}

export function getCurrentSignalAnalytics() {
    return {
        Vmax: Vmax_g,
        Vmin: Vmin_g,
        Vpp: Vpp_g,
        freq: freq_g,
        periodMS: periodMS_g,
        dutyCycle: dutyCycle_g,
    };
}

export function updateVoltmeterReading(voltage){
    document.querySelector(".voltmeter-voltage").innerHTML = `${voltage}V`;
}

export function navigateToPage(page){
    const voltmeterPage = document.querySelector(".main-voltmeter");
    const oscilloscopePage = document.querySelector(".main-oscilloscope");
    const generatorPage = document.querySelector(".main-generator");

    const highlightPill = document.querySelector(".highlightPill");

    const modeOssBtn = document.querySelector("#modeOss");
    const modeVoltBtn = document.querySelector("#modeVolt");
    const modeGeneratorBtn = document.querySelector("#modeGenerator");

    const signalPreferencesContainer = document.querySelector(".signalPreferencesContainer");
    const ossModeContainer = document.querySelector(".ossModeContainer");

    if(page === 'voltmeter'){
        voltmeterPage.classList.remove("inactive");
        oscilloscopePage.classList.add("inactive");
        generatorPage.classList.add("inactive");

        highlightPill.classList.remove("oscilloscope");
        highlightPill.classList.remove("generator");
        highlightPill.classList.add("voltmeter");

        oscilloscopePage.classList.add("inactive");

        signalPreferencesContainer.classList.add("inactive");
        ossModeContainer.classList.add("inactive");

        modeOssBtn.classList.remove("active");
        modeVoltBtn.classList.add("active");
        modeGeneratorBtn.classList.remove("active");
    } else if (page === 'oscilloscope'){
        oscilloscopePage.classList.remove("inactive");
        voltmeterPage.classList.add("inactive");
        generatorPage.classList.add("inactive");

        highlightPill.classList.remove("voltmeter");
        highlightPill.classList.remove("generator");

        highlightPill.classList.add("oscilloscope");
        voltmeterPage.classList.add("inactive");

        signalPreferencesContainer.classList.remove("inactive");
        ossModeContainer.classList.remove("inactive");

        modeOssBtn.classList.add("active");
        modeVoltBtn.classList.remove("active");
        modeGeneratorBtn.classList.remove("active");
    } else if (page === 'generator'){
        generatorPage.classList.remove("inactive");
        oscilloscopePage.classList.add("inactive");
        voltmeterPage.classList.add("inactive");

        highlightPill.classList.remove("oscilloscope");
        highlightPill.classList.remove("voltmeter");

        highlightPill.classList.add("generator");
        signalPreferencesContainer.classList.add("inactive");
        ossModeContainer.classList.add("inactive");

        modeOssBtn.classList.remove("active");
        modeVoltBtn.classList.remove("active");
        modeGeneratorBtn.classList.add("active");
    }

}

export function changeSignalPref(mode){
    const highlightPillSignal = document.querySelector(".highlightPillSignal");
    const modeHiRes = document.querySelector("#modeHiRes");
    const modePeak = document.querySelector("#modePeak");

    if(mode === 'hiRes'){
        highlightPillSignal.classList.remove("peak");
        highlightPillSignal.classList.add("hiRes");
        modeHiRes.classList.add("active");
        modePeak.classList.remove("active");
    } else {
        highlightPillSignal.classList.remove("hiRes");
        highlightPillSignal.classList.add("peak");
        modePeak.classList.add("active");
        modeHiRes.classList.remove("active");
    }
}

export function changeOscilloscopeMode(mode){
    const highlightPillOssMode = document.querySelector(".highlightPillOssMode");
    const modeRoll = document.querySelector("#modeRoll");
    const modeTrig = document.querySelector("#modeTrig");
    const modeRecord = document.querySelector("#modeRecord");
    const triggerConditionDiv = document.querySelector(".triggerConditionContainer");
    const recordLogicsContainer = document.querySelector(".recordLogicsContainer");

    if(mode === 'roll'){
        highlightPillOssMode.classList.remove("trigger");
        highlightPillOssMode.classList.remove("record");
        highlightPillOssMode.classList.add("roll");
        modeRoll.classList.add("active");
        modeTrig.classList.remove("active");
        modeRecord.classList.remove("active");
        triggerConditionDiv.classList.add("inactive");
        recordLogicsContainer.classList.add("inactive");
    } else if(mode === 'trigger'){
        highlightPillOssMode.classList.remove("roll");
        highlightPillOssMode.classList.remove("record");
        highlightPillOssMode.classList.add("trigger");
        modeRoll.classList.remove("active");
        modeTrig.classList.add("active");
        modeRecord.classList.remove("active");
        triggerConditionDiv.classList.remove("inactive");
        recordLogicsContainer.classList.add("inactive");
    } else if(mode === 'record'){
        highlightPillOssMode.classList.remove("roll");
        highlightPillOssMode.classList.remove("trigger");
        highlightPillOssMode.classList.add("record");
        modeRecord.classList.add("active");
        modeRoll.classList.remove("active");
        modeTrig.classList.remove("active");
        triggerConditionDiv.classList.add("inactive");
        recordLogicsContainer.classList.remove("inactive");
    }
}