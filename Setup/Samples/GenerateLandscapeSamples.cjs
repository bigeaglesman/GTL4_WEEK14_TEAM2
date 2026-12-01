// Deterministic numeric fixtures for the landscape importer; no external assets or packages.
// Run from any directory: node Setup/Samples/GenerateLandscapeSamples.cjs
const fs = require('node:fs');
const path = require('node:path');
const zlib = require('node:zlib');

const output = path.resolve(__dirname, '../../EngineResources/Landscape/Samples');
const tau = Math.PI * 2;
const images = new Map();

function crc32(bytes) {
    let crc = 0xffffffff;
    for (const byte of bytes) {
        crc ^= byte;
        for (let bit = 0; bit < 8; ++bit) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    return (crc ^ 0xffffffff) >>> 0;
}

function chunk(type, data) {
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const length = Buffer.alloc(4);
    length.writeUInt32BE(data.length);
    const crc = Buffer.alloc(4);
    crc.writeUInt32BE(crc32(body));
    return Buffer.concat([length, body, crc]);
}

function writePng(name, width, height, bitDepth, colorType, pixels) {
    const channels = colorType === 0 ? 1 : 4;
    const rowBytes = width * channels * bitDepth / 8;
    if (pixels.length !== rowBytes * height) throw new Error(`Invalid pixel count: ${name}`);
    images.set(name, { width, height, bitDepth, pixels });
    const rows = Buffer.alloc(height * (rowBytes + 1));
    for (let y = 0; y < height; ++y) pixels.copy(rows, y * (rowBytes + 1) + 1, y * rowBytes, (y + 1) * rowBytes);
    const header = Buffer.alloc(13);
    header.writeUInt32BE(width, 0);
    header.writeUInt32BE(height, 4);
    header[8] = bitDepth;
    header[9] = colorType;
    fs.writeFileSync(path.join(output, name), Buffer.concat([
        Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
        chunk('IHDR', header), chunk('IDAT', zlib.deflateSync(rows, { level: 9 })), chunk('IEND', Buffer.alloc(0)),
    ]));
}

function createDiagnosticSamples(heights, heightSize) {
    const flatHeight = Buffer.alloc(heightSize * heightSize * 2);
    const rawHeight = Buffer.alloc(heights.length);
    for (let offset = 0; offset < heights.length; offset += 2) {
        flatHeight.writeUInt16BE(32768, offset);
        rawHeight.writeUInt16LE(heights.readUInt16BE(offset), offset);
    }
    writePng('Heightmap_Flat.png', heightSize, heightSize, 16, 0, flatHeight);
    fs.writeFileSync(path.join(output, 'Heightmap.r16'), rawHeight);

    const size = 256;
    const zero = Buffer.alloc(size * size * 4);
    const pure = Buffer.alloc(zero.length);
    const unnormalized = Buffer.alloc(zero.length);
    const bands = [[64, 0, 0, 0], [64, 64, 0, 0], [0, 0, 64, 128], [64, 64, 64, 64]];
    for (let y = 0; y < size; ++y) {
        for (let x = 0; x < size; ++x) {
            const offset = (y * size + x) * 4;
            const layer = Math.floor(x / (size / 4));
            pure[offset + layer] = 255;
            unnormalized.set(bands[layer], offset);
        }
    }
    writePng('SplatMap_PureLayers.png', size, size, 8, 6, pure);
    writePng('SplatMap_Zero.png', size, size, 8, 6, zero);
    writePng('SplatMap_Unnormalized.png', size, size, 8, 6, unnormalized);

    const flatNormal = Buffer.alloc(128 * 128 * 4);
    for (let offset = 0; offset < flatNormal.length; offset += 4) flatNormal.set([128, 128, 255, 255], offset);
    writePng('Normal_Flat.png', 128, 128, 8, 6, flatNormal);
}

// A small bitmap font keeps the data preview independent of system fonts and packages.
const font = {
    A:[14,17,17,31,17,17,17], B:[30,17,17,30,17,17,30], C:[14,17,16,16,16,17,14],
    D:[30,17,17,17,17,17,30], E:[31,16,16,30,16,16,31], F:[31,16,16,30,16,16,16],
    G:[14,17,16,23,17,17,15], H:[17,17,17,31,17,17,17], I:[31,4,4,4,4,4,31],
    J:[7,2,2,2,2,18,12], K:[17,18,20,24,20,18,17], L:[16,16,16,16,16,16,31],
    M:[17,27,21,21,17,17,17], N:[17,25,21,19,17,17,17], O:[14,17,17,17,17,17,14],
    P:[30,17,17,30,16,16,16], Q:[14,17,17,17,21,18,13], R:[30,17,17,30,20,18,17],
    S:[15,16,16,14,1,1,30], T:[31,4,4,4,4,4,4], U:[17,17,17,17,17,17,14],
    V:[17,17,17,17,17,10,4], W:[17,17,17,21,21,21,10], X:[17,17,10,4,10,17,17],
    Y:[17,17,10,4,4,4,4], Z:[31,1,2,4,8,16,31],
    0:[14,17,19,21,25,17,14], 1:[4,12,4,4,4,4,14], 2:[14,17,1,2,4,8,31],
    3:[30,1,1,14,1,1,30], 4:[2,6,10,18,31,2,2], 5:[31,16,16,30,1,1,30],
    6:[14,16,16,30,17,17,14], 7:[31,1,2,4,8,8,8], 8:[14,17,17,14,17,17,14],
    9:[14,17,17,15,1,1,14], '/':[1,2,2,4,8,8,16], '-':[0,0,0,31,0,0,0],
    '=':[0,0,31,0,31,0,0], '.':[0,0,0,0,0,12,12],
};

function createPreview() {
    const width = 1280, height = 928;
    const canvas = Buffer.alloc(width * height * 4);
    const put = (x, y, color) => {
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        const offset = (y * width + x) * 4;
        canvas[offset] = color[0]; canvas[offset + 1] = color[1]; canvas[offset + 2] = color[2]; canvas[offset + 3] = 255;
    };
    for (let y = 0; y < height; ++y) for (let x = 0; x < width; ++x) put(x, y, [20, 27, 37]);
    const text = (label, x, y, scale = 2, color = [224, 231, 239]) => {
        for (const letter of label.toUpperCase()) {
            const rows = font[letter] || [];
            rows.forEach((bits, row) => {
                for (let col = 0; col < 5; ++col) if (bits & (1 << (4 - col)))
                    for (let dy = 0; dy < scale; ++dy) for (let dx = 0; dx < scale; ++dx)
                        put(x + col * scale + dx, y + row * scale + dy, color);
            });
            x += 6 * scale;
        }
    };
    const paint = (x0, y0, w, h, sample) => {
        for (let y = 0; y < h; ++y) for (let x = 0; x < w; ++x) put(x0 + x, y0 + y, sample(x / (w - 1), y / (h - 1)));
    };
    const rgba = (name, u, v, wrap = false) => {
        const image = images.get(name);
        if (wrap) { u -= Math.floor(u); v -= Math.floor(v); }
        const x = Math.min(image.width - 1, Math.max(0, Math.floor(u * image.width)));
        const y = Math.min(image.height - 1, Math.max(0, Math.floor(v * image.height)));
        return [...image.pixels.subarray((y * image.width + x) * 4, (y * image.width + x) * 4 + 4)];
    };
    const weights = (name, u, v) => {
        const values = rgba(name, u, v), sum = values.reduce((a, b) => a + b, 0);
        return sum ? values.map(value => value / sum) : [1, 0, 0, 0];
    };
    const names = ['Grass', 'Dirt', 'Rock', 'Sand'];
    const colors = [[74, 114, 44], [111, 75, 47], [115, 117, 120], [189, 167, 112]];
    const toLinear = value => value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
    const toSRGB = value => value <= 0.0031308 ? value * 12.92 : 1.055 * value ** (1 / 2.4) - 0.055;
    const colorReference = (name, u, v) => {
        const w = weights(name, u, v), result = [0, 0, 0];
        names.forEach((layer, i) => {
            const sample = rgba(`${layer}_Albedo.png`, u * 51.2, v * 51.2, true);
            for (let channel = 0; channel < 3; ++channel) result[channel] += toLinear(sample[channel] / 255) * w[i];
        });
        return result.map(value => Math.round(toSRGB(value) * 255));
    };
    text('LANDSCAPE VALIDATION DATA', 24, 20, 3);
    text('CPU DATA PREVIEW / NOT ENGINE OUTPUT', 24, 52, 2, [145, 163, 184]);
    const positions = [24, 448, 872];
    ['HEIGHTMAP 513 X 513','COLOR REFERENCE','LAYER DISTRIBUTION'].forEach((label, i) => text(label, positions[i], 88));
    const heightmap = images.get('Heightmap.png');
    let min = 65535, max = 0;
    for (let offset = 0; offset < heightmap.pixels.length; offset += 2) {
        const value = heightmap.pixels.readUInt16BE(offset); min = Math.min(min, value); max = Math.max(max, value);
    }
    paint(24, 114, 384, 384, (u, v) => {
        const x = Math.round(u * 512), y = Math.round(v * 512);
        const gray = Math.round((heightmap.pixels.readUInt16BE((y * 513 + x) * 2) - min) / (max - min) * 255);
        return [gray, gray, gray];
    });
    paint(448, 114, 384, 384, (u, v) => colorReference('SplatMap.png', u, v));
    paint(872, 114, 384, 384, (u, v) => {
        const w = weights('SplatMap.png', u, v);
        return [0, 1, 2].map(channel => Math.round(w.reduce((sum, weight, i) => sum + colors[i][channel] * weight, 0)));
    });
    names.forEach((name, i) => {
        const x = 24 + i * 312;
        text(`${name} - ALBEDO/NORMAL`, x, 526, 2);
        paint(x, 552, 136, 136, (u, v) => rgba(`${name}_Albedo.png`, u, v));
        paint(x + 148, 552, 136, 136, (u, v) => rgba(`${name}_Normal.png`, u, v));
    });
    const diagnostics = [['PURE LAYERS - RGBA','SplatMap_PureLayers.png'], ['ZERO WEIGHTS - GRASS','SplatMap_Zero.png'], ['UNNORMALIZED WEIGHTS','SplatMap_Unnormalized.png']];
    diagnostics.forEach(([label, file], i) => {
        text(label, positions[i], 726);
        paint(positions[i], 752, 384, 96, (u, v) => colorReference(file, u, v));
    });
    text('R=GRASS  G=DIRT  B=ROCK  A=SAND', 24, 876);
    text('64 QUADS X 8 CHUNKS / TILE WORLD SIZE 1000', 24, 900, 2, [145, 163, 184]);
    writePng('Preview.png', width, height, 8, 6, canvas);
}

function smoothstep(value) {
    const t = Math.max(0, Math.min(1, (value - 0.35) / 0.3));
    return t * t * (3 - 2 * t);
}

// Preserve a sum of exactly 255 after quantization, including the alpha weight.
function quantizeWeights(weights) {
    const scaled = weights.map(value => value * 255);
    const bytes = scaled.map(Math.floor);
    const order = [0, 1, 2, 3].sort((a, b) => (scaled[b] - bytes[b]) - (scaled[a] - bytes[a]));
    const missing = 255 - bytes.reduce((sum, value) => sum + value, 0);
    for (let i = 0; i < missing; ++i) ++bytes[order[i]];
    return bytes;
}

function generate() {
    fs.mkdirSync(output, { recursive: true });
    const heightSize = 513; // 64 quads * 8 components + 1 shared edge vertex.
    const heights = Buffer.alloc(heightSize * heightSize * 2);
    for (let y = 0; y < heightSize; ++y) {
        for (let x = 0; x < heightSize; ++x) {
            const u = x / (heightSize - 1), v = y / (heightSize - 1);
            const hill = 18 * Math.sin(tau * u) * Math.cos(tau * v);
            const ridge = 55 * Math.exp(-((u - 0.67) ** 2 + (v - 0.58) ** 2) / 0.012);
            const sample = Math.round(32768 + (hill + ridge) * 128);
            heights.writeUInt16BE(sample, (y * heightSize + x) * 2);
        }
    }
    writePng('Heightmap.png', heightSize, heightSize, 16, 0, heights);

    const splatSize = 256;
    const splat = Buffer.alloc(splatSize * splatSize * 4);
    for (let y = 0; y < splatSize; ++y) {
        for (let x = 0; x < splatSize; ++x) {
            const u = smoothstep(x / (splatSize - 1)), v = smoothstep(y / (splatSize - 1));
            const weights = quantizeWeights([(1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v]);
            splat.set(weights, (y * splatSize + x) * 4);
        }
    }
    writePng('SplatMap.png', splatSize, splatSize, 8, 6, splat);

    const colors = [[74, 114, 44], [111, 75, 47], [115, 117, 120], [189, 167, 112]];
    const names = ['Grass', 'Dirt', 'Rock', 'Sand'];
    const size = 128;
    names.forEach((name, layer) => {
        const albedo = Buffer.alloc(size * size * 4);
        const normal = Buffer.alloc(size * size * 4);
        const frequency = layer + 3;
        for (let y = 0; y < size; ++y) {
            for (let x = 0; x < size; ++x) {
                // Integer frequencies make both the color and bump functions periodic across tile edges.
                const u = x / size, v = y / size;
                const su = Math.sin(tau * frequency * u), cv = Math.cos(tau * (frequency + 1) * v);
                const shade = 1 + 0.16 * su * cv + 0.07 * Math.sin(tau * (u + v) * 9);
                const offset = (y * size + x) * 4;
                for (let c = 0; c < 3; ++c) albedo[offset + c] = Math.round(colors[layer][c] * shade);
                albedo[offset + 3] = 255;
                const dx = 0.025 * tau * frequency * Math.cos(tau * frequency * u) * cv;
                const dy = -0.025 * tau * (frequency + 1) * su * Math.sin(tau * (frequency + 1) * v);
                const length = Math.hypot(dx, dy, 1);
                [-dx / length, -dy / length, 1 / length].forEach((value, c) => {
                    normal[offset + c] = Math.round((value * 0.5 + 0.5) * 255);
                });
                normal[offset + 3] = 255;
            }
        }
        writePng(`${name}_Albedo.png`, size, size, 8, 6, albedo);
        writePng(`${name}_Normal.png`, size, size, 8, 6, normal);
        const material = {
            MaterialDomain: 'Surface', BlendMode: 'Opaque', ShadingModel: 'DefaultLit',
            BaseColor: { X: 1, Y: 1, Z: 1, W: 1 },
            SpecularColor: { X: 1, Y: 1, Z: 1 }, Shininess: 32,
            FlipNormalY: false, SamplerState: 'LinearWrap',
            Textures: [`Engine/Landscape/Samples/${name}_Albedo.png`, `Engine/Landscape/Samples/${name}_Normal.png`],
        };
        fs.writeFileSync(path.join(output, `${name}.mat`), JSON.stringify(material, null, 4) + '\n');
    });
    createDiagnosticSamples(heights, heightSize);
    createPreview();
    console.log(`Generated 4 layer materials, 10 default PNGs, 5 diagnostic PNGs, a 16bit RAW heightmap and Preview.png in ${output}`);
}

if (require.main === module) generate();
