#include "TestFramework.h"
#include "VulkanFixtureSkip.h"

#include <cellui/vulkan/Context.h>

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

using namespace cellui::vulkan;

namespace {
// A machine with no driver (CI) skips; a CPU rasteriser is enough to run the
// pipeline, though it is never what the renderer would pick.
std::unique_ptr<Context> makeContext() {
  std::string error;
  auto context = Context::create(true, &error);
  if (!context) vulkanFixtureUnavailable("no Vulkan device", error.c_str());
  return context;
}
}  // namespace

TEST(vulkan_query_reports_a_loader_or_says_why_not) {
  Capabilities caps = query();
  CHECK(caps.loader || !caps.error.empty());
  if (const DeviceInfo * d = caps.best(true)) CHECK(d->usable);
  // Without CPU rasterisers allowed, the best device is a real one.
  if (const DeviceInfo * d = caps.best(false)) CHECK(d->hardware());
}

TEST(vulkan_the_first_usable_device_of_the_system_is_used_whatever_its_type) {
  const auto device = [](const char * name, DeviceInfo::Type type, bool usable = true) {
    DeviceInfo d;
    d.name = name;
    d.type = type;
    d.usable = usable;
    return d;
  };
  const DeviceInfo cpu = device("cpu", DeviceInfo::Type::CPU), card = device("card", DeviceInfo::Type::DISCRETE),
                   built_in = device("built in", DeviceInfo::Type::INTEGRATED), old = device("old", DeviceInfo::Type::DISCRETE, false);
  const auto chosen = [](std::vector<DeviceInfo> devices, bool allow_cpu) {
    Capabilities caps;
    caps.devices = std::move(devices);
    const DeviceInfo * best = caps.best(allow_cpu);
    return best ? best->name : std::string();
  };
  CHECK(chosen({built_in, card}, false) == "built in");
  CHECK(chosen({card, built_in}, false) == "card");
  CHECK(chosen({old, built_in}, false) == "built in");
  CHECK(chosen({cpu, card}, true) == "card");
  CHECK(chosen({cpu}, true) == "cpu");
  CHECK(chosen({cpu}, false).empty());
  // The environment names another one.
  const char * before = std::getenv("CELLUI_VULKAN_DEVICE");
  const std::optional<std::string> kept = before ? std::optional<std::string>(before) : std::nullopt;
  setenv("CELLUI_VULKAN_DEVICE", "CARD", 1);
  CHECK(chosen({built_in, card}, false) == "card");
  CHECK(chosen({built_in}, false).empty());
  if (kept) setenv("CELLUI_VULKAN_DEVICE", kept->c_str(), 1);
  else unsetenv("CELLUI_VULKAN_DEVICE");
}

TEST(vulkan_fp16_target_keeps_values_above_one) {
  auto context = makeContext();
  if (!context) return;
  std::vector<float> rgba;
  std::string error;
  CHECK(context->renderAdditive(5, 3, {{6.0f, 0.5f, 0.0f, 1.0f}}, rgba, &error));
  CHECK(rgba.size() == 5 * 3 * 4);
  for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
    CHECK_NEAR(rgba[i], 6.0f, 1e-3f);
    CHECK_NEAR(rgba[i + 1], 0.5f, 1e-3f);
    CHECK_NEAR(rgba[i + 2], 0.0f, 1e-3f);
  }
}

TEST(vulkan_additive_blend_sums_light) {
  auto context = makeContext();
  if (!context) return;
  std::vector<float> rgba;
  std::string error;
  CHECK(context->renderAdditive(4, 4, {{6.0f, 0.0f, 0.25f, 0.0f}, {6.0f, 1.0f, 0.25f, 0.0f}}, rgba, &error));
  CHECK_NEAR(rgba[0], 12.0f, 1e-2f);
  CHECK_NEAR(rgba[1], 1.0f, 1e-3f);
  CHECK_NEAR(rgba[2], 0.5f, 1e-3f);
}

TEST(vulkan_cpu_rasteriser_is_not_hardware) {
  Capabilities caps = query();
  for (const DeviceInfo & d : caps.devices)
    if (d.type == DeviceInfo::Type::CPU) CHECK(!d.hardware());
}
