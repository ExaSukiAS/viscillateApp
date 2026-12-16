const graphContainer = document.querySelector(".generatorGraphContainer");

// fetch CSS colors
const styles = getComputedStyle(document.documentElement);
const colors = {};
const colorKeys = [
    'primary', 'primary-light', 'secondary', 'tertiary',
    'error', 'success', 'background', 'background-light',
    'background-lighter', 'text'
];
colorKeys.forEach((key) => {
    const value = styles.getPropertyValue(`--color-${key}`).trim();
    if (value) colors[key] = value;
});

function withAlpha(color, alpha) {
    if (!color) return `rgba(77, 141, 255, ${alpha})`;
    if (color.startsWith('#')) {
        const hex = color.length === 4
            ? `#${color[1]}${color[1]}${color[2]}${color[2]}${color[3]}${color[3]}`
            : color;
        if (hex.length === 7) {
            const a = Math.round(alpha * 255).toString(16).padStart(2, '0');
            return `${hex}${a}`;
        }
    }
    if (color.startsWith('rgb(')) {
        return color.replace('rgb(', 'rgba(').replace(')', `, ${alpha})`);
    }
    return color;
}

const waveColor = colors['primary'] || colors['primary-light'] || '#4d8dff';
const gridColor = colors['background-lighter'] || '#2a2d36';
const textColor = colors['text'] || '#9ca3af';

// Waveform configuration & state
const MIN_FREQ = 1;
const MAX_FREQ = 15_000_000;
const LOG_MAX_FREQ = 3;
const LOW_VOLTAGE = 0;
const HIGH_VOLTAGE = 3.3;

let currentFreq = 1000;   // Hz
let currentDuty = 50;     // %
let phaseOffset = 0;      // [0, 1) cycles
let isPropagating = false;
let rafId = null;
let lastTime = 0;

function getVisualParams(frequency) {
    const clamped = Math.min(MAX_FREQ, Math.max(MIN_FREQ, Number(frequency) || MIN_FREQ));
    const t = Math.log10(clamped) / LOG_MAX_FREQ; // 0..1

    return {
        cycles: 1.5 + t * 8.5,   // 1.5 cycles @ 1 Hz -> 10 cycles @ 15 MHz
        speed: 0.35 + t * 0.1,  // 0.35 cycles/sec -> 2.5 cycles/sec
    };
}

function buildSquareWaveData(cycles, dutyPct, phase) {
    const duty = Math.min(100, Math.max(0, Number(dutyPct) ?? 50)) / 100;

    if (duty <= 0) return [[0, 1], [LOW_VOLTAGE, LOW_VOLTAGE]];
    if (duty >= 1) return [[0, 1], [HIGH_VOLTAGE, HIGH_VOLTAGE]];

    const xs = [];
    const ys = [];

    const kStart = Math.floor(-phase);
    const kEnd = Math.ceil(cycles - phase);

    for (let k = kStart; k <= kEnd; k++) {
        const xRise = (k + phase) / cycles;
        const xFall = (k + duty + phase) / cycles;

        const a = Math.max(0, xRise);
        const b = Math.min(1, xFall);

        if (a < b) {
            if (xs.length === 0 && a > 0) {
                xs.push(0);
                ys.push(LOW_VOLTAGE);
            }
            if (a > 0) {
                xs.push(a);
                ys.push(LOW_VOLTAGE);
            }

            xs.push(a, b);
            ys.push(HIGH_VOLTAGE, HIGH_VOLTAGE);

            if (b < 1) {
                xs.push(b);
                ys.push(LOW_VOLTAGE);
            }
        }
    }

    if (xs.length === 0) {
        return [[0, 1], [LOW_VOLTAGE, LOW_VOLTAGE]];
    }

    if (xs[xs.length - 1] < 1) {
        xs.push(1);
        ys.push(LOW_VOLTAGE);
    }

    return [xs, ys];
}

const opts = {
    width: graphContainer.clientWidth || 600,
    height: graphContainer.clientHeight || 180,
    pxAlign: 0,
    padding: [10, 10, 10, 10],
    legend: { show: false },
    cursor: { show: false },
    select: { show: false },
    scales: {
        x: {
            time: false,
            range: () => [0, 1], // Keeps X locked at [0, 1] while updating data length
        },
        y: {
            auto: false,
            scan: false,
            range: [-0.5, 3.8], // 0 to 3.3 with top/bottom padding
        },
    },
    axes: [
        {
            splits: [0, 0.25, 0.5, 0.75, 1],
            values: () => [],
            size: 8,
            ticks: { show: false },
            border: { show: false },
            grid: { show: true, stroke: gridColor, width: 1, dash: [4, 4] },
        },
        {
            splits: [0, 1.65, 3.3],
            values: (u, vals) => vals.map((v) => (v === 3.3 ? '3.3' : v === 0 ? '0' : '')),
            size: 34,
            gap: 6,
            stroke: textColor,
            font: '11px Poppins, sans-serif',
            ticks: { show: false },
            border: { show: false },
            grid: { show: true, stroke: gridColor, width: 1, dash: [4, 4] },
        },
    ],
    series: [
        {},
        {
            stroke: waveColor,
            fill: withAlpha(waveColor, 0.14),
            width: 2.5,
            points: { show: false },
        },
    ],
};

let { cycles } = getVisualParams(currentFreq);
let data = buildSquareWaveData(cycles, currentDuty, phaseOffset);

const u = new uPlot(opts, data, graphContainer);

function renderWave() {
    const params = getVisualParams(currentFreq);
    data = buildSquareWaveData(params.cycles, currentDuty, phaseOffset);
    u.setData(data); // Triggers uPlot redraw with fixed [0, 1] & [-0.5, 3.8] bounds
}

function animate(now) {
    if (!isPropagating) return;

    const dt = Math.min(0.1, Math.max(0, (now - lastTime) / 1000));
    lastTime = now;

    const { speed } = getVisualParams(currentFreq);
    phaseOffset = (phaseOffset + speed * dt) % 1;

    renderWave();
    rafId = requestAnimationFrame(animate);
}

export function updateSquareWave(frequency, dutyCycle) {
    currentFreq = frequency;
    currentDuty = dutyCycle;
    renderWave();
}

export function toggleWavePropagation(state) {
    const nextState = Boolean(state);
    if (nextState === isPropagating) return;

    isPropagating = nextState;

    if (isPropagating) {
        lastTime = performance.now();
        rafId = requestAnimationFrame(animate);
    } else if (rafId !== null) {
        cancelAnimationFrame(rafId);
        rafId = null;
    }
}

new ResizeObserver(() => {
    if (graphContainer.clientWidth && graphContainer.clientHeight) {
        u.setSize({
            width: graphContainer.clientWidth,
            height: graphContainer.clientHeight,
        });
    }
}).observe(graphContainer);

// Start moving
toggleWavePropagation(true);
updateSquareWave(1000, 50);

// Automatically resize
const resizeObserver = new ResizeObserver((entries) => {
    for (let entry of entries) {
        const width = entry.contentRect.width;
        const height = entry.contentRect.height;
        if (width > 0 && height > 0) {
            u.setSize({ width, height });
        }
    }
});
resizeObserver.observe(graphContainer);