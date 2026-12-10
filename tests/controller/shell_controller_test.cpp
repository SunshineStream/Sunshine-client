/**
 * @file tests/controller/shell_controller_test.cpp
 * @brief Verifies recovery from removed virtual gamepads and preservation of live menu-controller references.
 */
// test header include
#include "src/input/shell_controller.h"

// standard includes
#include <algorithm>
#include <array>
#include <unordered_map>
#include <utility>
#include <vector>

// lib includes
#include <lizardbyte/common/testing.h>

// local includes
#include "src/input/controller_protocol.h"

/**
 * @brief A supporting host receives transport-independent model hints and the legacy family.
 */
TEST(ControllerProtocolTest, EncodesModelHints) {
  const auto feature = input::HOST_FEATURE_CONTROLLER_MODEL;
  const auto xbox = SDL_GAMEPAD_TYPE_XBOXONE;
  EXPECT_EQ(input::controller_arrival_type(feature, xbox, xbox, 0x045E, 0x02EA, false), 0x21);
  EXPECT_EQ(input::controller_arrival_type(feature, xbox, xbox, 0x045E, 0x0B20, false), 0x21);
  EXPECT_EQ(input::controller_arrival_type(feature, xbox, xbox, 0x24C6, 0x542A, false), 0x21);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_UNKNOWN, xbox, 0x24C6, 0x542A, false), 0x21);
  EXPECT_EQ(input::controller_arrival_type(feature, xbox, xbox, 0x045E, 0x0B12, false), 0x31);
  EXPECT_EQ(input::controller_arrival_type(feature, xbox, xbox, 0x045E, 0x0B13, false), 0x31);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_XBOX360, xbox, 0, 0, false), 0x11);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_PS4, xbox, 0, 0, false), 0x42);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_PS5, xbox, 0, 0, false), 0x52);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, xbox, 0, 0, false), 0x63);
}

/**
 * @brief Older hosts and controllers without exact profiles continue to receive family values.
 */
TEST(ControllerProtocolTest, KeepsLegacyFamilyForUnsupportedModelsAndHosts) {
  const auto feature = input::HOST_FEATURE_CONTROLLER_MODEL;
  const auto xbox = SDL_GAMEPAD_TYPE_XBOXONE;
  EXPECT_EQ(input::controller_arrival_type(0x02, xbox, xbox, 0x045E, 0x0B13, false), 0x01);
  EXPECT_EQ(input::controller_arrival_type(0, SDL_GAMEPAD_TYPE_UNKNOWN, xbox, 0x24C6, 0x542A, false), 0x00);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_PS3, xbox, 0, 0, false), 0x02);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, xbox, 0, 0, true), 0x03);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR, xbox, 0, 0, false), 0x03);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_STEAM, xbox, 0, 0, false), 0x04);
  EXPECT_EQ(input::controller_arrival_type(feature, SDL_GAMEPAD_TYPE_GAMECUBE, SDL_GAMEPAD_TYPE_GAMECUBE, 0, 0, false), 0x00);
}

/**
 * @brief Stable controller handle whose device can disappear from enumeration while its reference remains open.
 */
struct SDL_Gamepad {
  int slot = 0;  ///< Index into the fake registry, independent of the SDL instance ID.
};

namespace {
  // Exercise the upper half of SDL3's unsigned ID range.
  constexpr SDL_JoystickID FIRST_INSTANCE = 0x80000011U;

  /**
   * @brief Simulated SDL device and reference ownership counters.
   */
  struct Device {
    bool attached = true;  ///< Current connectivity.
    bool mapped = true;  ///< Whether the device is a gamepad.
    bool openable = true;  ///< Whether opening the device succeeds.
    bool removedWhileOpening = false;  ///< Simulate removal between enumeration and acquisition.
    SDL_GamepadButtonLabel south = SDL_GAMEPAD_BUTTON_LABEL_A;  ///< Physical label of the bottom face button.
    SDL_GamepadButtonLabel west = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;  ///< Physical label of the left face button.
    SDL_GamepadType type = SDL_GAMEPAD_TYPE_UNKNOWN;  ///< Real family reported by SDL.
    std::uint16_t vendor = 0;  ///< USB vendor identity.
    std::uint16_t product = 0;  ///< USB product identity.
    const char *name = nullptr;  ///< SDL gamepad name, if available.
    int references = 0;  ///< Outstanding SDL controller references.
    int opens = 0;  ///< Successful open calls.
    int closes = 0;  ///< Close calls, including detached candidates.
  };

  /**
   * @brief Mutable fake SDL data owned by the controller-test registry.
   */
  struct ControllerRegistry {
    std::array<Device, 5> devices;  ///< Devices survive removal until all open references are closed.
    std::array<SDL_Gamepad, 5> handles;  ///< Stable objects returned by successful opens.
    std::vector<int> available;  ///< Current enumeration order; removal changes indices, not identities.
    bool enumerationFailed = false;  ///< Simulated failure allocating the next enumeration.
    std::unordered_map<SDL_JoystickID *, std::vector<SDL_JoystickID>> enumerations;  ///< Snapshots owned by SDL until SDL_free.
    int enumerationCalls = 0;  ///< Detect unnecessary rescans while the active pad remains attached.
  };

  /**
   * @brief Access the registry shared with the C callback adapter.
   * @return Stable test registry, reset before every scenario.
   */
  ControllerRegistry &registry() {
    static ControllerRegistry state;
    return state;
  }

  /**
   * @brief Own an isolated SDL registry for one controller recovery scenario.
   */
  class ShellControllerTest: public BaseTest {  // NOSONAR(cpp:S3656) gtest fixture lifetime
  protected:
    /**
     * @brief Reset the fake registry and all reference counters before each test.
     */
    void SetUp() override {
      BaseTest::SetUp();
      registry().devices = {};
      registry().handles = {};
      registry().available.clear();
      registry().enumerationCalls = 0;
      registry().enumerationFailed = false;
      registry().enumerations.clear();
    }

    /** @brief Check that all SDL enumeration snapshots were released. */
    void TearDown() override {
      EXPECT_TRUE(registry().enumerations.empty());
      BaseTest::TearDown();
    }

    /**
     * @brief Add a device without delivering a device-added notification to the recovery code.
     * @param id Stable registry identity.
     */
    void attach(int id) const {
      registry().handles[id].slot = id;
      registry().available.push_back(id);
    }

    /**
     * @brief Remove a device from enumeration while retaining its outstanding SDL handle.
     * @param id Stable registry identity.
     */
    void detach(int id) const {
      registry().devices[id].attached = false;
      registry().available.erase(std::remove(registry().available.begin(), registry().available.end(), id), registry().available.end());
    }
  };
}  // namespace

extern "C" {
  const char *SDL_GetGamepadName(const SDL_Gamepad *controller) {
    return registry().devices[controller->slot].name;
  }

  SDL_GamepadType SDL_GetRealGamepadType(const SDL_Gamepad *controller) {
    return registry().devices[controller->slot].type;
  }

  std::uint16_t SDL_GetGamepadVendor(const SDL_Gamepad *controller) {
    return registry().devices[controller->slot].vendor;
  }

  std::uint16_t SDL_GetGamepadProduct(const SDL_Gamepad *controller) {
    return registry().devices[controller->slot].product;
  }

  SDL_JoystickID SDL_GetGamepadID(const SDL_Gamepad *controller) {
    return FIRST_INSTANCE + controller->slot;
  }

  SDL_GamepadButtonLabel SDL_GetGamepadButtonLabel(const SDL_Gamepad *controller, SDL_GamepadButton button) {
    const auto &device = registry().devices[controller->slot];
    return button == SDL_GAMEPAD_BUTTON_SOUTH ? device.south : device.west;
  }

  SDL_JoystickID *SDL_GetGamepads(int *count) {
    ++registry().enumerationCalls;
    *count = 0;
    if (registry().enumerationFailed) {
      return nullptr;
    }
    std::vector<SDL_JoystickID> snapshot(registry().available.size() + 1);
    for (const int slot : registry().available) {
      if (registry().devices[slot].mapped) {
        snapshot[(*count)++] = FIRST_INSTANCE + slot;
      }
    }
    snapshot[*count] = 0;
    auto *ids = snapshot.data();
    registry().enumerations.try_emplace(ids, std::move(snapshot));
    return ids;
  }

  void SDL_free(void *memory) {
    if (memory != nullptr) {
      EXPECT_EQ(registry().enumerations.erase(static_cast<SDL_JoystickID *>(memory)), 1U);
    }
  }

  SDL_Gamepad *SDL_OpenGamepad(SDL_JoystickID instance) {
    if (instance < FIRST_INSTANCE || instance - FIRST_INSTANCE >= registry().devices.size()) {
      return nullptr;
    }
    const auto id = instance - FIRST_INSTANCE;
    auto &device = registry().devices[id];
    if (!device.openable) {
      return nullptr;
    }
    ++device.references;
    ++device.opens;
    if (device.removedWhileOpening) {
      device.attached = false;
    }
    return &registry().handles[id];
  }

  const SDL_Gamepad *SDL_GetGamepadFromID(SDL_JoystickID instance) {
    if (instance < FIRST_INSTANCE || instance - FIRST_INSTANCE >= registry().devices.size()) {
      return nullptr;
    }
    const auto id = instance - FIRST_INSTANCE;
    return registry().devices[id].references > 0 ? &registry().handles[id] : nullptr;
  }

  void SDL_CloseGamepad(const SDL_Gamepad *controller) {
    auto &device = registry().devices[controller->slot];
    EXPECT_GT(device.references, 0);
    --device.references;
    ++device.closes;
  }

  bool SDL_GamepadConnected(const SDL_Gamepad *controller) {
    return registry().devices[controller->slot].attached;
  }
}

namespace {
  /**
   * @brief Both distinct adapter names use Xbox glyphs when their product ID has no SDL layout.
   */
  TEST_F(ShellControllerTest, RecognizesXboxWirelessAdapterWithoutAKnownProductId) {
    attach(0);
    attach(1);
    attach(2);
    registry().devices[0].vendor = 0x045e;
    registry().devices[0].name = input::XBOX_WIRELESS_ADAPTER_GAMEPAD_NAME;
    registry().devices[1].vendor = 0x045e;
    registry().devices[1].name = input::XBOX_WIRELESS_ADAPTER_SHARE_GAMEPAD_NAME;
    registry().devices[2].vendor = 0x045e;
    registry().devices[2].name = "Xbox Wireless Controller";

    const auto *adapter = SDL_OpenGamepad(FIRST_INSTANCE);
    const auto *share = SDL_OpenGamepad(FIRST_INSTANCE + 1);
    const auto *other = SDL_OpenGamepad(FIRST_INSTANCE + 2);
    EXPECT_STRNE(SDL_GetGamepadName(adapter), SDL_GetGamepadName(share));
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), input::GamepadGlyphs::xbox_one_series);
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE + 1), input::GamepadGlyphs::xbox_one_series);
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE + 2), input::GamepadGlyphs::generic);
    SDL_CloseGamepad(other);
    SDL_CloseGamepad(share);
    SDL_CloseGamepad(adapter);
  }

  /**
   * @brief Open every connected gamepad, switch ownership by instance, and retain the right references.
   */
  TEST_F(ShellControllerTest, TracksGamepadsAndSelectsTheDeviceThatSuppliedInput) {
    attach(0);
    attach(1);
    registry().devices[1].type = SDL_GAMEPAD_TYPE_PS4;
    input::ShellGamepads gamepads;
    gamepads.refresh();
    gamepads.open(FIRST_INSTANCE + 1);
    EXPECT_EQ(registry().devices[0].references, 1);
    EXPECT_EQ(registry().devices[1].references, 1);

    auto *active = SDL_OpenGamepad(FIRST_INSTANCE);
    ASSERT_TRUE(input::use_shell_controller(&active, FIRST_INSTANCE + 1));
    EXPECT_EQ(SDL_GetGamepadID(active), FIRST_INSTANCE + 1);
    EXPECT_EQ(input::gamepad_glyphs(SDL_GetGamepadID(active)), input::GamepadGlyphs::dualshock4);
    EXPECT_EQ(registry().devices[0].references, 1);
    EXPECT_EQ(registry().devices[1].references, 2);
    EXPECT_TRUE(input::use_shell_controller(&active, FIRST_INSTANCE + 1));
    EXPECT_EQ(registry().devices[1].references, 2);
    EXPECT_FALSE(input::use_shell_controller(&active, 0));
    EXPECT_EQ(SDL_GetGamepadID(active), FIRST_INSTANCE + 1);

    detach(1);
    gamepads.refresh();
    EXPECT_EQ(registry().devices[1].references, 1);
    SDL_CloseGamepad(active);
    gamepads.clear();
    EXPECT_EQ(registry().devices[0].references, 0);
    EXPECT_EQ(registry().devices[1].references, 0);
  }

  /**
   * @brief Choose artwork by SDL type and model, with generic hints for IDs without an open handle.
   */
  TEST_F(ShellControllerTest, SelectsThePhysicalGlyphFamilyByTypeAndDeviceIdentity) {
    using input::GamepadGlyphs;
    attach(0);
    const auto *controller = SDL_OpenGamepad(FIRST_INSTANCE);
    auto &pad = registry().devices[0];

    struct GlyphCase {
      SDL_GamepadType type;  ///< SDL's detected family.
      std::uint16_t vendor;  ///< Physical vendor ID.
      std::uint16_t product;  ///< Physical product ID.
      GamepadGlyphs expected;  ///< Glyph set selected for the device.
    };

    constexpr std::array cases {
      GlyphCase {SDL_GAMEPAD_TYPE_UNKNOWN, 0, 0, GamepadGlyphs::generic},
      GlyphCase {SDL_GAMEPAD_TYPE_XBOX360, 0x045e, 0x0289, GamepadGlyphs::xbox_original},
      GlyphCase {SDL_GAMEPAD_TYPE_XBOX360, 0x045e, 0x028e, GamepadGlyphs::xbox360},
      GlyphCase {SDL_GAMEPAD_TYPE_XBOXONE, 0x045e, 0x0b13, GamepadGlyphs::xbox_one_series},
      GlyphCase {SDL_GAMEPAD_TYPE_PS3, 0, 0, GamepadGlyphs::dualshock3},
      GlyphCase {SDL_GAMEPAD_TYPE_PS4, 0, 0, GamepadGlyphs::dualshock4},
      GlyphCase {SDL_GAMEPAD_TYPE_PS5, 0, 0, GamepadGlyphs::dualsense},
      GlyphCase {SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 0x057e, 0x2009, GamepadGlyphs::switch_pro},
      GlyphCase {SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO, 0x057e, 0x2069, GamepadGlyphs::switch_2_pro},
      GlyphCase {SDL_GAMEPAD_TYPE_STEAM, 0x28de, 0x1102, GamepadGlyphs::generic},
      GlyphCase {SDL_GAMEPAD_TYPE_STEAM, 0x28de, 0x1302, GamepadGlyphs::steam_controller_2},
      GlyphCase {SDL_GAMEPAD_TYPE_UNKNOWN, 0x28de, 0x1303, GamepadGlyphs::steam_controller_2},
      GlyphCase {SDL_GAMEPAD_TYPE_STEAM, 0x28de, 0x1304, GamepadGlyphs::steam_controller_2},
      GlyphCase {SDL_GAMEPAD_TYPE_GAMECUBE, 0, 0, GamepadGlyphs::gamecube},
      GlyphCase {SDL_GAMEPAD_TYPE_GAMECUBE, 0x057e, 0x2073, GamepadGlyphs::gamecube_switch_2},
    };
    for (const auto &entry : cases) {
      pad.type = entry.type;
      pad.vendor = entry.vendor;
      pad.product = entry.product;
      EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), entry.expected);
    }
    pad.type = SDL_GAMEPAD_TYPE_UNKNOWN;
    pad.vendor = 0;
    pad.product = 0;
    pad.name = "Original Xbox Controller #2";
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), GamepadGlyphs::xbox_original);
    pad.name = nullptr;
    pad.south = SDL_GAMEPAD_BUTTON_LABEL_CROSS;
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), GamepadGlyphs::dualshock3);
    pad.south = SDL_GAMEPAD_BUTTON_LABEL_B;
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), GamepadGlyphs::switch_pro);
    pad.south = SDL_GAMEPAD_BUTTON_LABEL_A;
    pad.west = SDL_GAMEPAD_BUTTON_LABEL_B;
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), GamepadGlyphs::gamecube);
    EXPECT_EQ(input::gamepad_glyphs(0), GamepadGlyphs::generic);
    SDL_CloseGamepad(controller);
    EXPECT_EQ(input::gamepad_glyphs(FIRST_INSTANCE), GamepadGlyphs::generic);
  }

  /**
   * @brief A newly appearing host virtual pad must not steal the working menu controller.
   */
  TEST_F(ShellControllerTest, PreservesTheWorkingControllerAndItsReference) {
    attach(0);
    auto *active = SDL_OpenGamepad(FIRST_INSTANCE);
    attach(1);
    registry().available = {1, 0};
    EXPECT_FALSE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, &registry().handles[0]);
    EXPECT_EQ(registry().devices[0].references, 1);
    EXPECT_EQ(registry().devices[0].closes, 0);
    EXPECT_EQ(registry().devices[1].opens, 0);
    EXPECT_EQ(registry().enumerationCalls, 0);
    SDL_CloseGamepad(active);
  }

  /**
   * @brief Quit-related removal falls back to a pad that was already attached, without any new ADDED event.
   */
  TEST_F(ShellControllerTest, ReplacesARemovedPrimaryWithAnAlreadyConnectedPad) {
    attach(0);
    attach(1);
    auto *active = SDL_OpenGamepad(FIRST_INSTANCE);
    detach(0);
    EXPECT_TRUE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, &registry().handles[1]);
    EXPECT_EQ(registry().devices[0].closes, 1);
    EXPECT_EQ(registry().devices[0].references, 0);
    EXPECT_EQ(registry().devices[1].references, 1);
    EXPECT_FALSE(input::recover_shell_controller(&active));
    EXPECT_EQ(registry().devices[1].opens, 1);
    SDL_CloseGamepad(active);
  }

  /**
   * @brief A removal handler may already have closed the reference before input polling scans the remaining ports.
   */
  TEST_F(ShellControllerTest, AcquiresExistingDevicesAfterTheRemovalHandlerClosesThePrimary) {
    attach(0);
    attach(1);
    auto *active = SDL_OpenGamepad(FIRST_INSTANCE);
    detach(0);
    SDL_CloseGamepad(active);
    active = nullptr;
    EXPECT_TRUE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, &registry().handles[1]);
    EXPECT_EQ(registry().devices[0].closes, 1);
    SDL_CloseGamepad(active);
  }

  /**
   * @brief Recovery retries after a temporary empty device list even when no hotplug event accompanies its return.
   */
  TEST_F(ShellControllerTest, RetriesWithoutRenderingOrDeviceAddedEvents) {
    attach(0);
    auto *active = SDL_OpenGamepad(FIRST_INSTANCE);
    detach(0);
    EXPECT_TRUE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, nullptr);
    EXPECT_FALSE(input::recover_shell_controller(&active));
    attach(1);
    EXPECT_TRUE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, &registry().handles[1]);
    EXPECT_EQ(registry().devices[0].closes, 1);
    SDL_CloseGamepad(active);
  }

  /**
   * @brief Unmapped, failed and concurrently removed candidates cannot prevent selection of a later live controller.
   */
  TEST_F(ShellControllerTest, SkipsUnavailableCandidatesAndClosesDetachedReferences) {
    for (int id = 0; id < 5; ++id) {
      attach(id);
    }
    registry().devices[0].mapped = false;
    registry().devices[1].openable = false;
    registry().devices[2].removedWhileOpening = true;
    SDL_Gamepad *active = nullptr;
    EXPECT_TRUE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, &registry().handles[3]);
    EXPECT_EQ(registry().devices[0].opens + registry().devices[1].opens, 0);
    EXPECT_EQ(registry().devices[2].closes, 1);
    EXPECT_EQ(registry().devices[2].references, 0);
    EXPECT_EQ(registry().devices[4].opens, 0);
    SDL_CloseGamepad(active);
  }

  /**
   * @brief No device or a null ownership slot does not report a spurious controller handoff every input frame.
   */
  TEST_F(ShellControllerTest, HandlesAbsentDevicesAndNullOwnershipSlots) {
    EXPECT_FALSE(input::recover_shell_controller(nullptr));
    EXPECT_EQ(registry().enumerationCalls, 0);
    SDL_Gamepad *active = nullptr;
    EXPECT_FALSE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, nullptr);
    attach(0);
    registry().devices[0].removedWhileOpening = true;
    EXPECT_FALSE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, nullptr);
    EXPECT_EQ(registry().devices[0].references, 0);
    EXPECT_EQ(registry().devices[0].closes, 1);
  }

  /**
   * @brief Recovery retries after SDL fails to allocate its gamepad snapshot.
   */
  TEST_F(ShellControllerTest, RecoversAfterAnEnumerationFailure) {
    attach(2);
    registry().enumerationFailed = true;
    SDL_Gamepad *active = nullptr;
    EXPECT_FALSE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, nullptr);
    registry().enumerationFailed = false;
    EXPECT_TRUE(input::recover_shell_controller(&active));
    EXPECT_EQ(active, &registry().handles[2]);
    SDL_CloseGamepad(active);
  }
}  // namespace
