#include <cellui/HdrBloom.h>

#include <cellui/Color.h>
#include <cellui/HdrSplit.h>

#include <algorithm>
#include <cmath>

namespace cellui {

namespace {

// Three box blurs approximate a Gaussian of deviation `sigma`, along one axis of `n` lines of `len`
// samples with `stride` between samples of a line and `step` between lines. Edges read as transparent.
// The running sum is a double: a line cut out of a picture then gives what the whole line does, to far
// below a level, wherever it starts.
void blurAxis(std::vector<float> & data, std::vector<float> & tmp, int len, int lines, size_t stride, size_t step, float sigma) {
  if (sigma < 0.3f || len <= 0) return;
  // Box widths whose three passes have the variance of the Gaussian (the usual three-box recipe).
  const int passes = 3;
  float ideal = std::sqrt(12.0f * sigma * sigma / passes + 1.0f);
  int lower = static_cast<int>(std::floor(ideal));
  if (lower % 2 == 0) lower--;
  lower = std::max(lower, 1);
  int upper = lower + 2;
  int small = static_cast<int>(std::lround((12.0f * sigma * sigma - passes * lower * lower - 4.0f * passes * lower - 3.0f * passes) / (-4.0f * lower - 4.0f)));
  tmp.resize(data.size());
  for (int pass = 0; pass < passes; pass++) {
    int radius = ((pass < small ? lower : upper) - 1) / 2;
    if (radius <= 0) continue;
    const double norm = 1.0 / static_cast<double>(2 * radius + 1);
    for (int line = 0; line < lines; line++) {
      const float * in = &data[static_cast<size_t>(line) * step];
      float * out = &tmp[static_cast<size_t>(line) * step];
      double sum = 0.0;
      for (int i = 0; i <= std::min(radius, len - 1); i++) sum += in[static_cast<size_t>(i) * stride];
      for (int i = 0; i < len; i++) {
        out[static_cast<size_t>(i) * stride] = static_cast<float>(sum * norm);
        int add = i + radius + 1, drop = i - radius;
        if (add < len) sum += in[static_cast<size_t>(add) * stride];
        if (drop >= 0) sum -= in[static_cast<size_t>(drop) * stride];
      }
    }
    data.swap(tmp);
  }
}

void blurPlane(std::vector<float> & plane, std::vector<float> & tmp, int width, int height, float sigma) {
  blurAxis(plane, tmp, width, height, 1, static_cast<size_t>(width), sigma);
  blurAxis(plane, tmp, height, width, static_cast<size_t>(width), 1, sigma);
}

// The window's blur radius is twice its deviation.
float coreSigma(int cell_h, const BloomLook & look) { return look.core_radius * static_cast<float>(std::max(cell_h, 1)) / 2.0f; }
float haloSigma(int cell_h, const BloomLook & look) { return look.halo_radius * static_cast<float>(std::max(cell_h, 1)) / 2.0f; }

// The halo is smooth, so it is blurred on a grid `factor` times coarser (a power of two, which keeps
// its blocks on the same pixels whatever part of a picture is cut out, so long as the part starts on one).
int haloFactor(int cell_h, const BloomLook & look) { return haloGridFactor(haloSigma(cell_h, look)); }

// The mean of each `factor` x `factor` block (the last ones are partial).
std::vector<float> downsample(const std::vector<float> & plane, int width, int height, int factor, int & low_w, int & low_h) {
  low_w = (width + factor - 1) / factor;
  low_h = (height + factor - 1) / factor;
  std::vector<float> low(static_cast<size_t>(low_w) * static_cast<size_t>(low_h));
  for (int ly = 0; ly < low_h; ly++) {
    const int y0 = ly * factor, y1 = std::min(y0 + factor, height);
    for (int lx = 0; lx < low_w; lx++) {
      const int x0 = lx * factor, x1 = std::min(x0 + factor, width);
      double sum = 0.0;
      for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) sum += plane[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
      low[static_cast<size_t>(ly) * static_cast<size_t>(low_w) + static_cast<size_t>(lx)] = static_cast<float>(sum / static_cast<double>((y1 - y0) * (x1 - x0)));
    }
  }
  return low;
}

// `out` += gain * the coarse plane, enlarged bilinearly to the full size.
void addUpsampled(std::vector<float> & out, const std::vector<float> & low, int low_w, int low_h, int width, int height, int factor, float gain) {
  const float inv = 1.0f / static_cast<float>(factor);
  for (int y = 0; y < height; y++) {
    float fy = (static_cast<float>(y) + 0.5f) * inv - 0.5f;
    int y0 = static_cast<int>(std::floor(fy));
    float ty = fy - static_cast<float>(y0);
    int ya = std::clamp(y0, 0, low_h - 1), yb = std::clamp(y0 + 1, 0, low_h - 1);
    for (int x = 0; x < width; x++) {
      float fx = (static_cast<float>(x) + 0.5f) * inv - 0.5f;
      int x0 = static_cast<int>(std::floor(fx));
      float tx = fx - static_cast<float>(x0);
      int xa = std::clamp(x0, 0, low_w - 1), xb = std::clamp(x0 + 1, 0, low_w - 1);
      auto at = [&](int xx, int yy) { return low[static_cast<size_t>(yy) * static_cast<size_t>(low_w) + static_cast<size_t>(xx)]; };
      float top = at(xa, ya) + (at(xb, ya) - at(xa, ya)) * tx;
      float bottom = at(xa, yb) + (at(xb, yb) - at(xa, yb)) * tx;
      out[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] += gain * (top + (bottom - top) * ty);
    }
  }
}

}  // namespace

int haloGridFactor(float sigma) {
  int factor = 1;
  while (factor < 8 && sigma / static_cast<float>(factor * 2) >= 2.0f) factor *= 2;
  return factor;
}

float ditherNoise(int x, int y, int channel) {
  // Interleaved gradient noise (Jimenez): a fixed function of the position, with each channel's pattern
  // shifted so the three do not line up. The amplitude is 0.49 of a level either way, never 0.5.
  // Positions are never negative, so truncation is the fraction (no floor() call, which is the cost here).
  const double px = static_cast<double>(x) + 37.0 * channel, py = static_cast<double>(y) + 17.0 * channel;
  double inner = 0.06711056 * px + 0.00583715 * py;
  inner -= static_cast<double>(static_cast<int64_t>(inner));
  double n = 52.9829189 * inner;
  n -= static_cast<double>(static_cast<int64_t>(n));
  return static_cast<float>((n - 0.5) * 0.98);
}

std::vector<float> flattenEncoded(const Image & image, int cell_h, const BloomLook & look) {
  const int w = image.width, h = image.height;
  if (!image.isHdr() || w <= 0 || h <= 0 || image.hdr.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return {};
  const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
  const float scale = image.hdr_scale > 0.0f && std::isfinite(image.hdr_scale) ? image.hdr_scale : 1.0f;
  const float * src = image.hdr.data();

  // The glow to add, per channel, in true linear Rec.2020 units. Only where the picture has light past white.
  std::vector<float> glow[3];
  const bool no_excess_known = image.hdr_peak > 0.0f && image.hdr_peak <= 1.0f;
  bool any = false;
  if (!no_excess_known) {
    for (size_t i = 0; i < count && !any; i++) {
      const float * p = src + i * 4;
      if (std::max({p[0], p[1], p[2]}) * scale > 1.0f) any = true;
    }
  }
  if (any) {
    const float inv_range = 1.0f / kHdrGlowRange;
    std::vector<float> excess[3];
    for (auto & plane : excess) plane.resize(count);
    for (size_t i = 0; i < count; i++) {
      const float * p = src + i * 4;
      if (look.keep_hue) {
        // The source's hue (its strongest channel scaled to 1) times how far that channel is over white.
        const float peak = std::max({p[0], p[1], p[2]}) * scale;
        if (peak > 1.0f) {
          const float amount = (peak - 1.0f) * inv_range / peak * scale;
          for (int c = 0; c < 3; c++) excess[c][i] = std::max(p[c], 0.0f) * amount;
        }
      } else {
        for (int c = 0; c < 3; c++) excess[c][i] = std::max(p[c] * scale - 1.0f, 0.0f) * inv_range;
      }
    }
    const float core_gain = look.core_gain;
    const float halo_gain = look.halo_gain;
    const int factor = haloFactor(cell_h, look);
    std::vector<float> tmp;
    for (int c = 0; c < 3; c++) {
      glow[c].assign(count, 0.0f);
      int low_w = 0, low_h = 0;
      std::vector<float> low = downsample(excess[c], w, h, factor, low_w, low_h);
      blurPlane(low, tmp, low_w, low_h, haloSigma(cell_h, look) / static_cast<float>(factor));
      addUpsampled(glow[c], low, low_w, low_h, w, h, factor, halo_gain);
      blurPlane(excess[c], tmp, w, h, coreSigma(cell_h, look));
      for (size_t i = 0; i < count; i++) glow[c][i] += core_gain * excess[c][i];
    }
  }

  // One loop: scale, add the glow, gamut and tone map, encode. A pixel the same as the one before it (most of a
  // scope) costs a comparison.
  std::vector<float> out(count * 4);
  float last_in[7] = {-1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f};
  float last_out[3] = {0.0f, 0.0f, 0.0f};
  for (size_t i = 0; i < count; i++) {
    const float * p = src + i * 4;
    float in[7] = {p[0], p[1], p[2], p[3], 0.0f, 0.0f, 0.0f};
    if (any) {
      in[4] = glow[0][i];
      in[5] = glow[1][i];
      in[6] = glow[2][i];
    }
    if (!std::equal(in, in + 7, last_in)) {
      std::copy(in, in + 7, last_in);
      Color light = Color::linear(std::max(p[0] * scale + in[4], 0.0f), std::max(p[1] * scale + in[5], 0.0f), std::max(p[2] * scale + in[6], 0.0f));
      auto encoded = light.toSrgbFloat();
      std::copy(encoded.begin(), encoded.end(), last_out);
    }
    float * o = &out[i * 4];
    o[0] = last_out[0];
    o[1] = last_out[1];
    o[2] = last_out[2];
    o[3] = std::clamp(p[3], 0.0f, 1.0f);
  }
  return out;
}

std::vector<uint32_t> quantiseEncoded(const std::vector<float> & rgba, int width, int height, int origin_x, int origin_y, bool premultiplied) {
  std::vector<uint32_t> out(static_cast<size_t>(std::max(width, 0)) * static_cast<size_t>(std::max(height, 0)));
  if (rgba.size() < out.size() * 4) return {};
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      const float * p = &rgba[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4];
      long alpha = std::lround(std::clamp(p[3], 0.0f, 1.0f) * 255.0f);
      long level[3];
      for (int c = 0; c < 3; c++) {
        float v = std::clamp(p[c], 0.0f, 1.0f) * 255.0f + ditherNoise(origin_x + x, origin_y + y, c);
        level[c] = static_cast<long>(std::clamp(v, 0.0f, 255.0f) + 0.5f);  // v is not negative: this is lround without the call
        if (premultiplied) level[c] = std::min(level[c], alpha);
      }
      out[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] =
          Image::pack(static_cast<uint8_t>(level[0]), static_cast<uint8_t>(level[1]), static_cast<uint8_t>(level[2]), static_cast<uint8_t>(alpha));
    }
  }
  return out;
}

namespace {

Image flattenFull(const Image & image, int cell_h, std::vector<float> * encoded_out, bool quantise) {
  if (!image.isHdr()) return image;
  Image out = image;
  out.hdr.clear();
  out.hdr.shrink_to_fit();
  out.hdr_scale = 1.0f;
  out.hdr_peak = 0.0f;
  std::vector<float> encoded = flattenEncoded(image, cell_h);
  if (quantise) {
    out.pixels = quantiseEncoded(encoded, image.width, image.height);
  } else {
    out.pixels.clear();
    out.encoded = encoded;
  }
  if (encoded_out) *encoded_out = std::move(encoded);
  return out;
}

}  // namespace

int hdrBloomReach(int cell_h) {
  double sigma = haloSigma(cell_h, kCpuBloom);
  return static_cast<int>(std::ceil(3.5 * sigma)) + 4 + haloFactor(cell_h, kCpuBloom);
}

Image flattenHdr(const Image & image, int cell_h, HdrFlattenState * state, bool quantise) {
  if (!image.isHdr() || !state) return flattenFull(image, cell_h, nullptr, quantise);
  const int w = image.width, h = image.height;
  HdrFlattenState & s = *state;
  const bool same = s.source.size() == image.hdr.size() && s.result.width == w && s.result.height == h && s.cell_h == cell_h &&
                    s.scale == image.hdr_scale && s.peak == image.hdr_peak && s.quantised == quantise &&
                    (!quantise || s.result.pixels.size() == static_cast<size_t>(w) * static_cast<size_t>(h)) && s.encoded.size() == static_cast<size_t>(w) * static_cast<size_t>(h) * 4;
  if (!same) {
    s.result = flattenFull(image, cell_h, &s.encoded, quantise);
    s.source = image.hdr;
    s.cell_h = cell_h;
    s.scale = image.hdr_scale;
    s.peak = image.hdr_peak;
    s.quantised = quantise;
    return s.result;
  }
  // The rectangle of pixels whose floats differ.
  int x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (int y = 0; y < h; y++) {
    const float * a = &image.hdr[static_cast<size_t>(y) * static_cast<size_t>(w) * 4];
    const float * b = &s.source[static_cast<size_t>(y) * static_cast<size_t>(w) * 4];
    if (std::equal(a, a + static_cast<size_t>(w) * 4, b)) continue;
    for (int x = 0; x < w; x++) {
      if (!std::equal(a + x * 4, a + x * 4 + 4, b + x * 4)) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
      }
    }
    y0 = std::min(y0, y);
    y1 = std::max(y1, y);
  }
  s.result.version = image.version;
  s.result.cols = image.cols;
  s.result.rows = image.rows;
  s.result.pad = image.pad;
  if (x1 < 0) return s.result;  // nothing changed
  const int reach = hdrBloomReach(cell_h);
  const int grid = haloFactor(cell_h, kCpuBloom);
  // What changes is the damage grown by the reach; it is computed from a crop twice the reach around the
  // damage, so the crop's own edge (where the blur sees transparency) never touches a pixel kept. The crop
  // starts and ends on the halo's grid, so its blocks are the picture's own.
  auto clampx = [&](int v) { return std::clamp(v, 0, w); };
  auto clampy = [&](int v) { return std::clamp(v, 0, h); };
  auto down = [&](int v) { return v / grid * grid; };
  auto up = [&](int v, int limit) { return std::min((v + grid - 1) / grid * grid, limit); };
  const int ux0 = clampx(x0 - reach), uy0 = clampy(y0 - reach), ux1 = clampx(x1 + 1 + reach), uy1 = clampy(y1 + 1 + reach);
  const int cx0 = down(clampx(x0 - 2 * reach)), cy0 = down(clampy(y0 - 2 * reach));
  const int cx1 = up(clampx(x1 + 1 + 2 * reach), w), cy1 = up(clampy(y1 + 1 + 2 * reach), h);
  Image crop;
  crop.width = cx1 - cx0;
  crop.height = cy1 - cy0;
  crop.hdr_scale = image.hdr_scale;
  crop.hdr_peak = image.hdr_peak;
  crop.hdr.resize(static_cast<size_t>(crop.width) * static_cast<size_t>(crop.height) * 4);
  for (int y = cy0; y < cy1; y++) {
    const float * from = &image.hdr[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(cx0)) * 4];
    std::copy(from, from + static_cast<size_t>(crop.width) * 4, &crop.hdr[static_cast<size_t>(y - cy0) * static_cast<size_t>(crop.width) * 4]);
  }
  const std::vector<float> done = flattenEncoded(crop, cell_h);
  for (int y = uy0; y < uy1; y++) {
    const float * from = &done[(static_cast<size_t>(y - cy0) * static_cast<size_t>(crop.width) + static_cast<size_t>(ux0 - cx0)) * 4];
    std::copy(from, from + static_cast<size_t>(ux1 - ux0) * 4, &s.encoded[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(ux0)) * 4]);
  }
  if (!quantise) {
    s.source = image.hdr;
    s.result.encoded = s.encoded;
    return s.result;
  }
  // Stage B for the rectangle, from the picture's own positions (the noise does not depend on the crop).
  const int rw = ux1 - ux0, rh = uy1 - uy0;
  std::vector<float> region(static_cast<size_t>(rw) * static_cast<size_t>(rh) * 4);
  for (int y = 0; y < rh; y++) {
    const float * from = &s.encoded[(static_cast<size_t>(uy0 + y) * static_cast<size_t>(w) + static_cast<size_t>(ux0)) * 4];
    std::copy(from, from + static_cast<size_t>(rw) * 4, &region[static_cast<size_t>(y) * static_cast<size_t>(rw) * 4]);
  }
  const std::vector<uint32_t> pixels = quantiseEncoded(region, rw, rh, ux0, uy0);
  for (int y = 0; y < rh; y++) {
    std::copy(&pixels[static_cast<size_t>(y) * static_cast<size_t>(rw)], &pixels[static_cast<size_t>(y) * static_cast<size_t>(rw)] + rw,
              &s.result.pixels[static_cast<size_t>(uy0 + y) * static_cast<size_t>(w) + static_cast<size_t>(ux0)]);
  }
  s.source = image.hdr;
  return s.result;
}

}  // namespace cellui
