#ifndef BYD_KOSTAL_RS485_H
#define BYD_KOSTAL_RS485_H
#include <stdint.h>
#include <atomic>
#include "Rs485InverterProtocol.h"

#define SECONDARY_CONTACTOR_PIN 33

class KostalInverterProtocol : public Rs485InverterProtocol {
 public:
  const char* name() override { return Name; }
  bool setup() override;
  void receive();
  void update_values();
  bool supports_reset() override { return true; }
  void request_reset(uint16_t offline_s) override;
  static constexpr const char* Name = "BYD HVS/HVM via Kostal RS485";

 private:
  int baud_rate() { return 57600; }
  void float2frame(uint8_t* arr, float value, uint8_t framepointer);
  bool check_kostal_frame_crc(int len);
  /* How many value updates we can go without inverter gets reported as missing
  e.g. value set to 12, 12*5sec=60seconds without comm before event is raised */
  const int RS485_HEALTHY = 12;

  const uint8_t KOSTAL_FRAMEHEADER[5] = {0x62, 0xFF, 0x02, 0xFF, 0x29};
  const uint8_t KOSTAL_FRAMEHEADER2[5] = {0x63, 0xFF, 0x02, 0xFF, 0x29};
  int16_t average_temperature_dC = 0;
  uint8_t incoming_message_counter = RS485_HEALTHY;
  bool inverter_detected = false;
  int8_t f2_startup_count = 0;

  bool info_sent = false;
  unsigned long currentMillis;
  unsigned long startupMillis = 0;
  unsigned long contactorMillis = 0;
  unsigned long contactorcloseTimerStart = 0;
  bool contactorcloseTimerActive = false;
  unsigned long startupTimerStart = 0;
  bool startupTimerActive = false;

  /* Inverter reset, see handle_reset() */
  enum class ResetState : uint8_t { IDLE, WAIT_FOR_LOW_CURRENT, OFFLINE };
  static constexpr unsigned long RESET_PAUSE_MIN_MS = 2000;       // Lets the inverter read the 0 A limits first
  static constexpr unsigned long RESET_PAUSE_TIMEOUT_MS = 10000;  // Still current after this: give up
  static constexpr int16_t RESET_MAX_CURRENT_dA = 18;             // Same limit as the battery pause uses
  static constexpr uint8_t RESET_RECONNECT_GRACE = 120;           // Seconds the inverter gets to start polling again
  bool handle_reset();
  void end_reset_pause();
  std::atomic<uint16_t> reset_request_s{0};  // Written by the MQTT task, 0 = no request
  ResetState reset_state = ResetState::IDLE;
  unsigned long reset_state_start = 0;
  unsigned long reset_offline_ms = 0;
  bool reset_owns_pause = false;

  uint16_t rx_index = 0;
  bool RX_allow = false;

  union f32b {
    float f;
    uint8_t b[4];
  };

  // clang-format off
uint8_t BATTERY_INFO[40] = {
    0x00,                         // First zero byte pointer
    0xE2, 0xFF, 0x02, 0xFF, 0x29, // Frame header
    // NOTE: This is the UNSTUFFED frame. null_stuffer() inserts the COBS pointers
    // when the frame is sent, so all real 0x00 bytes must be kept as 0x00 here.
    0x33, 0x33, 0xAF, 0x43,       // Max Voltage (overwritten in update_values)
    0x00, 0x00, 0xD8, 0x56,       // Manufacture date (Epoch time) (BYD: GetBatteryInfo this[0x10ac])
    0xF5, 0x42, 0x45, 0x06,       // Battery Serial number, confirmed: read back as BMS Serial Number
    0x00, 0x00, 0xC8, 0x41,       // Nominal Capacity, Ah (float32) (0x10b4)
                                  //   Inverter reports Nameplate Energy = this * info Max Voltage
    0x1A, 0x03,                   // Battery Firmware, modbus register 586 / 0x24A, U32 (0x10b8)
                                  //   Confirmed read back by the inverter as 794. Read as minor
                                  //   then major that is 3.26, matching the 3.22 and 3.24 that
                                  //   BYD packs are seen reporting elsewhere.
    0x01,                         // (BYD: GetBatteryInfo this[0x10ba])
    0x00,                         // ?
    0x59, 0x42,                   // Vendor identifier
                                  //       0x59 0x42 -> 'YB' -> BYD
                                  //       0x59 0x44 -> 'YD' -> Dyness
    0x00, 0x00,                   // (BYD: GetBatteryInfo this[0x10be])
    0x09, 0x00,                   // Battery Model ID (uint16), confirmed: read back as sent.
                                  //   9 = HVM 19.3 (280-403 V, 50 A), the label entry closest
                                  //   to the emulated pack. Identification only - it does not
                                  //   clamp voltage or current, see KOSTAL-RS485-NOTES.md.
    0x07, 0x00,                   // Number of blocks in series (uint16)
                                  //   7 = the module count of an HVM 19.3, matching the
                                  //   model id above. The reference HVS 7.7 log sent 3.
    0xA0,                         // ?
    0x64,                         // State of Health, % (uint8), confirmed by probing 35-37
                                  //   with 100/80/60: the inverter read back 100.
                                  //   Overwritten in update_values()
    0x50, 0x3C,                   // ?
    0x89, // CRC
    0x00};
  // clang-format on

  // values in CYCLIC_DATA will be overwritten at update_values()

  // clang-format off
uint8_t CYCLIC_DATA[64] = {
    0x00,                          // First zero byte pointer
    0xE2, 0xFF, 0x02, 0xFF, 0x29,  // Frame header
    0x1D, 0x5A, 0x85, 0x43,        // Current Voltage            (float32)   Bytes  6- 9    Modbus register 216
    0x00, 0x00, 0x8D, 0x43,        // Max Voltage                (float32)   Bytes 10-13
    0x00, 0x00, 0xAC, 0x41,        // Battery Temperature        (float32)   Bytes 14-17    Modbus register 214
    0x00, 0x00, 0x00, 0x00,        // Peak Current (1s period?)  (float32)   Bytes 18-21
    0x00, 0x00, 0x00, 0x00,        // Avg current  (1s period?)  (float32)   Bytes 22-25
    0x00, 0x00, 0x48, 0x42,        // Max discharge current      (float32)   Bytes 26-29    Sunspec: ADisChaMax
    0x00, 0x00, 0xC8, 0x41,        // Battery gross capacity, Ah (float32)   Bytes 30-33    Modbus register 512
    0x00, 0x00, 0xA0, 0x41,        // Max charge current         (float32)   Bytes 34-37    0.0f when SoC is 100%, Sunspec: AChaMax
    0xCD, 0xCC, 0xB4, 0x41,        // MaxCellTemp                (float32)   Bytes 38-41
    0x00, 0x00, 0xA4, 0x41,        // MinCellTemp                (float32)   Bytes 42-45
    0xA4, 0x70, 0x55, 0x40,        // MaxCellVolt                (float32)   Bytes 46-49
    0x7D, 0x3F, 0x55, 0x40,        // MinCellVolt                (float32)   Bytes 50-53

    0xFE, 0x04,  // Bytes 54-55, Cycle count (uint16)
    0x00,        // Byte 56, charge/discharge control, 0=disable, 1=enable
    0x00,        // Byte 57, When SoC is 100%, seen as 0x40
    0x64,        // Byte 58, SoC (uint8)
    0x00,        // Byte 59, Unknown
    0x00,        // Byte 60, Unknown
    0x01,        // Byte 61, Unknown, 1 only at first frame, 0 otherwise
    0x00,        // Byte 62, CRC
    0x00};
  // clang-format on

  // FE 04 01 40 xx 01 01 02 yy (fully charged)
  // FE 02 01 02 xx 01 01 02 yy (charging or discharging)

  uint8_t STATUS_FRAME[9] = {
      0x00, 0xE2, 0xFF, 0x02, 0xFF, 0x29,  //header
      0x06,                                //Unknown (battery status/error?)
      0xEF,                                //CRC
      0x00                                 //endbyte
  };

  uint8_t ACK_FRAME[8] = {0x07, 0xE3, 0xFF, 0x02, 0xFF, 0x29, 0xF4, 0x00};

  uint8_t RS485_RXFRAME[300];

  bool register_content_ok = false;
};

#endif
