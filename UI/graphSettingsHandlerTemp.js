import { changeDisplayTimeFrame, changeGraphVoltageRange } from "./graph.js";

const timeFrameSlider = document.querySelector("#timeFrameSlider");
const voltageLimitSlider = document.querySelector("#voltageLimitSlider");
const voltageOffsetSlider = document.querySelector("#voltageOffsetSlider");

const timeFrameTextBox = document.querySelector("#timeFrameTextBox");
const voltageLimitTextBox = document.querySelector("#voltageLimitTextBox");
const voltageOffsetTextBox = document.querySelector("#voltageOffsetTextBox");

// Tracks current validated values
const state = {
  timeFrame: 100,
  voltageLimit: 50,
  voltageOffset: 0,
};

// Minimum and maximum value boundaries (matching slider min/max)
const timeFrameRange = [0.01, 2000];
const voltageLimitRange = [1, 50];
const voltageOffsetRange = [-50, 50];

const DECIMAL_PRECISION = 6;

function normalizeNumber(num) {
  const rounded = Number(num.toFixed(DECIMAL_PRECISION));
  return Object.is(rounded, -0) || rounded === 0 ? 0 : rounded;
}

function clamp(value, min, max) {
  return Math.min(max, Math.max(min, value));
}

function formatNumber(value) {
  return String(normalizeNumber(value));
}

// Filters invalid characters without losing cursor position.
// Allows digits, one decimal point (normalizing ',' to '.'), and an optional leading '-'.
function sanitizeNumericInput(raw, cursorPos, allowNegative) {
  const safeCursor = typeof cursorPos === "number" ? cursorPos : raw.length;
  let out = "";
  let hasDecimal = false;
  let newCursor = 0;

  for (let i = 0; i < raw.length; i++) {
    if (i === safeCursor) {
      newCursor = out.length;
    }

    let ch = raw[i];
    if (ch === ",") ch = ".";

    if (ch >= "0" && ch <= "9") {
      out += ch;
    } else if (ch === "." && !hasDecimal) {
      hasDecimal = true;
      out += ch;
    } else if (ch === "-" && allowNegative && out.length === 0) {
      out += ch;
    }
  }

  if (safeCursor >= raw.length) {
    newCursor = out.length;
  }

  return { value: out, cursor: newCursor };
}

function isCompleteNumericString(str) {
  return /^-?(?:\d+\.?\d*|\.\d+)$/.test(str);
}

// Debounce with flush() so Enter, blur, and slider release can commit immediately
function debounce(func, delay = 400) {
  let timer = null;
  let pendingArgs = null;

  const debounced = (...args) => {
    pendingArgs = args;
    clearTimeout(timer);
    timer = setTimeout(() => {
      timer = null;
      const argsToUse = pendingArgs;
      pendingArgs = null;
      func(...argsToUse);
    }, delay);
  };

  debounced.flush = () => {
    if (timer !== null) {
      clearTimeout(timer);
      timer = null;
      const argsToUse = pendingArgs;
      pendingArgs = null;
      func(...argsToUse);
    }
  };

  return debounced;
}

let lastSentSignature = `${state.timeFrame}:${state.voltageLimit}:${state.voltageOffset}`;

function sendGraphSettings() {
  const signature = `${state.timeFrame}:${state.voltageLimit}:${state.voltageOffset}`;
  if (signature === lastSentSignature) return;
  lastSentSignature = signature;

  window.chrome?.webview?.postMessage?.(`graphSettings:${signature}`);
  changeGraphVoltageRange(
    normalizeNumber(state.voltageOffset - state.voltageLimit),
    normalizeNumber(state.voltageOffset + state.voltageLimit)
  );
  changeDisplayTimeFrame(state.timeFrame);
}

const updateGraphSettings = debounce(sendGraphSettings, 400);

// Calculates the exact horizontal position for the floating textbox relative to the slider thumb position.
function updateFloatingInputPosition(sliderElement, textBoxElement, valueOverride) {
  const width = sliderElement.clientWidth;
  if (width <= 0) return;

  const parsedMin = parseFloat(sliderElement.min);
  const parsedMax = parseFloat(sliderElement.max);
  const parsedSliderVal = parseFloat(sliderElement.value);

  const min = Number.isFinite(parsedMin) ? parsedMin : 0;
  const max = Number.isFinite(parsedMax) ? parsedMax : 100;
  const val = Number.isFinite(valueOverride)
    ? valueOverride
    : Number.isFinite(parsedSliderVal)
      ? parsedSliderVal
      : min;

  const thumbWidth = 20;
  const span = max - min;
  const percent = span > 0 ? clamp((val - min) / span, 0, 1) : 0;

  // Calculate pixel offset accounting for thumb radius centered over track ends
  const offset = percent * (width - thumbWidth) + thumbWidth / 2;

  // Center the floating box over the thumb (using CSS transform for centering)
  textBoxElement.style.left = `${offset}px`;
  textBoxElement.style.transform = "translateX(-50%)";
}

function bindRangeControl({ slider, textBox, range, getValue, setValue }) {
  const [min, max] = range;
  const allowNegative = min < 0;
  const rawStep = parseFloat(slider.step);
  const step = Number.isFinite(rawStep) && rawStep > 0 ? rawStep : 1;

  let valueOnFocus = getValue();

  function applyValue(rawValue, { updateTextBox = true, flush = false } = {}) {
    const clamped = normalizeNumber(clamp(rawValue, min, max));

    setValue(clamped);
    slider.value = String(clamped);

    if (updateTextBox) {
      textBox.value = formatNumber(clamped);
    }

    updateFloatingInputPosition(slider, textBox, clamped);
    updateGraphSettings();

    if (flush) {
      updateGraphSettings.flush();
    }
  }

  function commitTextBox({ flush = true } = {}) {
    const { value: sanitized } = sanitizeNumericInput(
      textBox.value,
      textBox.value.length,
      allowNegative
    );

    if (!isCompleteNumericString(sanitized)) {
      const fallback = getValue();
      textBox.value = formatNumber(fallback);
      slider.value = String(fallback);
      updateFloatingInputPosition(slider, textBox, fallback);
      if (flush) updateGraphSettings.flush();
      return;
    }

    const parsed = Number(sanitized);
    if (Number.isNaN(parsed)) {
      const fallback = getValue();
      textBox.value = formatNumber(fallback);
      if (flush) updateGraphSettings.flush();
      return;
    }

    applyValue(parsed, { updateTextBox: true, flush });
  }

  // Slider events
  slider.addEventListener("input", () => {
    const parsed = parseFloat(slider.value);
    if (!Number.isFinite(parsed)) return;
    applyValue(parsed, { updateTextBox: true, flush: false });
  });

  slider.addEventListener("change", () => {
    const parsed = parseFloat(slider.value);
    if (!Number.isFinite(parsed)) return;
    applyValue(parsed, { updateTextBox: true, flush: true });
  });

  // Textbox events
  textBox.addEventListener("focus", () => {
    valueOnFocus = getValue();
  });

  textBox.addEventListener("input", () => {
    const raw = textBox.value;
    const cursorPos = textBox.selectionStart;
    const { value: sanitized, cursor } = sanitizeNumericInput(
      raw,
      cursorPos,
      allowNegative
    );

    // Only touch textBox.value if illegal characters had to be stripped
    if (sanitized !== raw) {
      textBox.value = sanitized;
      textBox.setSelectionRange(cursor, cursor);
    }

    // Leave incomplete states ("", "-", ".", "-.") untouched while the user is typing
    if (!isCompleteNumericString(sanitized)) {
      return;
    }

    const parsed = Number(sanitized);
    if (Number.isNaN(parsed)) return;

    // Update slider & debounced output without rewriting textBox.value mid-edit
    applyValue(parsed, { updateTextBox: false, flush: false });
  });

  textBox.addEventListener("blur", () => {
    commitTextBox({ flush: true });
  });

  textBox.addEventListener("keydown", (e) => {
    if (e.key === "Enter") {
      e.preventDefault();
      commitTextBox({ flush: true });
      valueOnFocus = getValue();
      textBox.select();
    } else if (e.key === "Escape") {
      e.preventDefault();
      applyValue(valueOnFocus, { updateTextBox: true, flush: true });
      textBox.blur();
    } else if (e.key === "ArrowUp" || e.key === "ArrowDown") {
      e.preventDefault();
      const direction = e.key === "ArrowUp" ? 1 : -1;
      const multiplier = e.shiftKey ? 10 : 1;

      const { value: sanitized } = sanitizeNumericInput(
        textBox.value,
        textBox.value.length,
        allowNegative
      );
      const base = isCompleteNumericString(sanitized)
        ? Number(sanitized)
        : getValue();
      const safeBase = Number.isFinite(base) ? base : getValue();

      applyValue(safeBase + direction * step * multiplier, {
        updateTextBox: true,
        flush: false,
      });
    }
  });

  // Sync initial DOM state
  const initial = normalizeNumber(clamp(getValue(), min, max));
  setValue(initial);
  slider.value = String(initial);
  textBox.value = formatNumber(initial);
  updateFloatingInputPosition(slider, textBox, initial);

  return () => updateFloatingInputPosition(slider, textBox, getValue());
}

const repositionCallbacks = [
  bindRangeControl({
    slider: timeFrameSlider,
    textBox: timeFrameTextBox,
    range: timeFrameRange,
    getValue: () => state.timeFrame,
    setValue: (val) => {
      state.timeFrame = val;
    },
  }),
  bindRangeControl({
    slider: voltageLimitSlider,
    textBox: voltageLimitTextBox,
    range: voltageLimitRange,
    getValue: () => state.voltageLimit,
    setValue: (val) => {
      state.voltageLimit = val;
    },
  }),
  bindRangeControl({
    slider: voltageOffsetSlider,
    textBox: voltageOffsetTextBox,
    range: voltageOffsetRange,
    getValue: () => state.voltageOffset,
    setValue: (val) => {
      state.voltageOffset = val;
    },
  }),
];

function initializePositions() {
  repositionCallbacks.forEach((reposition) => reposition());
}

// Automatically repositions floating inputs when .graphSettings transitions out of .inactive
if (typeof ResizeObserver !== "undefined") {
  const observer = new ResizeObserver(initializePositions);
  observer.observe(timeFrameSlider);
  observer.observe(voltageLimitSlider);
  observer.observe(voltageOffsetSlider);
}

window.addEventListener("load", initializePositions);
window.addEventListener("resize", initializePositions);