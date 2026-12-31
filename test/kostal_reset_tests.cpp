#include <Arduino.h>
#include <HardwareSerial.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>

#include "../Software/src/communication/contactorcontrol/comm_contactorcontrol.h"
#include "../Software/src/datalayer/datalayer.h"
#include "../Software/src/devboard/safety/safety.h"
#include "../Software/src/devboard/utils/events.h"
#include "../Software/src/inverter/BYD-CAN.h"
#include "../Software/src/inverter/INVERTERS.h"
#include "../Software/src/inverter/KOSTAL-RS485.h"

// The inverter reset: the Kostal must see the emulator disappear and come back as after a boot,
// without the emulator raising an error or opening GPIO33 under load. The batteries stay allowed to be closed.

class KostalReset : public ::testing::Test {
 protected:
  // Leaked: the RS485 receiver list keeps a pointer to every instance ever made
  KostalInverterProtocol& kostal = *new KostalInverterProtocol();
  uint64_t now = 100000;

  void SetUp() override {
    set_millis64(now);
    user_selected_inverter_contactor_mode = inverter_contactor_mode_enum::NoWorkaround;
    contactor_control_enabled = false;
    setBatteryPause(false, false, EquipmentStop::UNCHANGED, false);
    datalayer.system.status.inverter_allows_contactor_closing = true;
    datalayer.aggregate.current_dA = 0;
    Serial2.rx_buffer.clear();
    Serial2.tx_buffer.clear();
    kostal.update_values();
    run(3);
    request(0x84a);
    run(31);
    ASSERT_TRUE(allowed());
    clear_pin_writes();
  }

  void TearDown() override {
    contactor_control_enabled = false;
    setBatteryPause(false, false, EquipmentStop::UNCHANGED, false);
    Serial2.rx_buffer.clear();
    Serial2.tx_buffer.clear();
    set_millis64(0);
  }

  // What GPIO33 was last driven to, -1 if untouched since the last clear_pin_writes()
  int gpio33() {
    int value = -1;
    for (const PinWrite& write : get_pin_writes()) {
      if (write.pin == SECONDARY_CONTACTOR_PIN) {
        value = write.value;
      }
    }
    return value;
  }

  bool allowed() { return datalayer.system.status.inverter_allows_contactor_closing; }

  // The core loop, at one pass and one value update per second
  void run(int seconds) {
    for (int i = 0; i < seconds; i++) {
      now += 1000;
      set_millis64(now);
      kostal.receive();
      kostal.update_values();
    }
  }

  // Sends a request from the inverter and returns the number of bytes answered
  size_t request(uint16_t code) {
    // First byte points past the payload: no zero bytes inside, as the codes used here have none
    std::string f = {0x09, 0x62, (char)0xFF, 0x02, (char)0xFF, 0x29, (char)(code & 0xFF), (char)(code >> 8)};
    unsigned sum = 0;
    for (size_t i = 1; i < f.size(); i++) {
      sum += (uint8_t)f[i];
    }
    f.push_back((char)(-sum & 0xFF));
    f.push_back('\0');
    Serial2.tx_buffer.clear();
    Serial2.rx_buffer = f;
    for (int i = 0; i < 20; i++) {
      kostal.receive();
    }
    return Serial2.tx_buffer.size();
  }
};

TEST_F(KostalReset, OnlyOfferedByProtocolsThatImplementIt) {
  EXPECT_TRUE(kostal.supports_reset());
  BydCanInverter byd;
  EXPECT_FALSE(byd.supports_reset());
}

TEST_F(KostalReset, OpensAndStaysSilentThenStartsOverAsAfterBoot) {
  EXPECT_EQ(request(0x44a), 64u);
  kostal.request_reset(60);
  run(1);
  EXPECT_TRUE(emulator_pause_request_ON);
  EXPECT_EQ(gpio33(), -1);
  EXPECT_EQ(request(0x44a), 64u) << "The inverter must be able to read the 0 A limits";

  run(3);
  EXPECT_EQ(gpio33(), HIGH);
  EXPECT_TRUE(allowed());
  EXPECT_EQ(request(0x44a), 0u);
  run(50);
  EXPECT_EQ(request(0x84a), 0u);
  EXPECT_EQ(gpio33(), HIGH);
  EXPECT_NE(get_event_pointer(EVENT_MODBUS_INVERTER_MISSING)->state, EVENT_STATE_ACTIVE);

  run(12);
  EXPECT_FALSE(emulator_pause_request_ON);
  EXPECT_EQ(gpio33(), HIGH);
  EXPECT_EQ(request(0x44a), 0u) << "Cyclic data waits for the battery info, as after a boot";
  EXPECT_EQ(request(0x84a), 40u);
  EXPECT_EQ(request(0x44a), 64u);
  run(29);
  EXPECT_EQ(gpio33(), HIGH);
  run(3);
  EXPECT_EQ(gpio33(), LOW);
  EXPECT_TRUE(allowed());
}

TEST_F(KostalReset, GivesUpInsteadOfOpeningUnderLoad) {
  datalayer.aggregate.current_dA = -100;
  kostal.request_reset(60);
  run(9);
  EXPECT_TRUE(emulator_pause_request_ON);
  run(5);
  EXPECT_FALSE(emulator_pause_request_ON);
  EXPECT_EQ(gpio33(), -1);
  EXPECT_EQ(request(0x44a), 64u);
}

TEST_F(KostalReset, KeepsAPauseTheUserAskedFor) {
  setBatteryPause(true, false, EquipmentStop::UNCHANGED, false);
  kostal.request_reset(10);
  run(20);
  EXPECT_EQ(request(0x84a), 40u);
  EXPECT_TRUE(emulator_pause_request_ON);
}

TEST_F(KostalReset, LeavesGpio33AloneWithGpioContactorControl) {
  contactor_control_enabled = true;
  kostal.request_reset(60);
  run(10);
  EXPECT_EQ(gpio33(), -1);
  EXPECT_EQ(request(0x44a), 0u);
}

TEST_F(KostalReset, ARequestDuringAResetDoesNotExtendIt) {
  kostal.request_reset(30);
  run(10);
  kostal.request_reset(300);
  run(30);
  EXPECT_EQ(request(0x84a), 40u);
  run(20);
  EXPECT_EQ(request(0x44a), 64u);
}

TEST_F(KostalReset, UsbLogShowsTheFramesOnlyWhenEnabled) {
  Serial.tx_buffer.clear();
  EXPECT_EQ(request(0x44a), 64u);
  EXPECT_EQ(Serial.tx_buffer, "");

  user_selected_kostal_usb_logging = true;
  EXPECT_EQ(request(0x44a), 64u);
  std::string log = Serial.tx_buffer;
  EXPECT_NE(log.find(") RX 09 62 FF 02 FF 29 4A 04 "), std::string::npos) << log;
  EXPECT_NE(log.find(") TX "), std::string::npos) << log;
  EXPECT_EQ(std::count(log.begin(), log.end(), '\n'), 2);
  EXPECT_EQ(log.find("CRC"), std::string::npos);

  // A full USB buffer costs log lines, never the answer
  Serial.tx_buffer.clear();
  Serial.tx_space = 0;
  EXPECT_EQ(request(0x44a), 64u);
  EXPECT_EQ(Serial.tx_buffer, "");
  Serial.tx_space = 1024;
  EXPECT_EQ(request(0x44a), 64u);
  EXPECT_NE(Serial.tx_buffer.find("[2 RS485 frames not printed]"), std::string::npos);

  // A damaged frame is shown and marked
  Serial.tx_buffer.clear();
  Serial2.rx_buffer = std::string("\x09\x62\xFF\x02\xFF\x29\x4A\x04\x55\x00", 10);
  for (int i = 0; i < 20; i++) {
    kostal.receive();
  }
  EXPECT_NE(Serial.tx_buffer.find("RX CRC error"), std::string::npos);

  user_selected_kostal_usb_logging = false;
  Serial.tx_buffer.clear();
}
