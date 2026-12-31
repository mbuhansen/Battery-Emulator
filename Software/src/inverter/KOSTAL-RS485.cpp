#include "KOSTAL-RS485.h"
#include <algorithm>
#include <cstdlib>
#include "../battery/BATTERIES.h"
#include "../communication/contactorcontrol/comm_contactorcontrol.h"
#include "../datalayer/datalayer.h"
#include "../devboard/hal/hal.h"
#include "../devboard/safety/safety.h"
#include "../devboard/utils/events.h"
#include "INVERTERS.h"

void KostalInverterProtocol::float2frame(uint8_t* arr, float value, uint8_t framepointer) {
  f32b g;
  g.f = value;
  arr[framepointer] = g.b[0];
  arr[framepointer + 1] = g.b[1];
  arr[framepointer + 2] = g.b[2];
  arr[framepointer + 3] = g.b[3];
}

static void dbg_timestamp(void) {
  logging.printf("[");
  logging.print(millis());
  logging.printf(" ms] ");
}

// Prints a frame as sent on the bus to USB serial. Like the CAN logging, a line is only written when the TX buffer
// has room for all of it, so a slow or missing USB host never delays the answer to the inverter.
static void log_frame_usb(const uint8_t* frame, int len, const char* prefix) {
  static constexpr int MAX_BYTES = 80;  // The longest known frame is 64
  static uint32_t lines_dropped = 0;
  if (!user_selected_kostal_usb_logging) {
    return;
  }
  char line[MAX_BYTES * 3 + 64];
  size_t size = 0;
  if (lines_dropped > 0) {
    size = snprintf(line, sizeof(line), "[%lu RS485 frames not printed]\r\n", (unsigned long)lines_dropped);
  }
  const unsigned long now = millis();
  size += snprintf(line + size, sizeof(line) - size, "(%lu.%03lu) %s", now / 1000, now % 1000, prefix);
  for (int i = 0; i < std::min(len, MAX_BYTES); i++) {
    static const char HEX_DIGITS[] = "0123456789ABCDEF";
    line[size++] = ' ';
    line[size++] = HEX_DIGITS[frame[i] >> 4];
    line[size++] = HEX_DIGITS[frame[i] & 0x0F];
  }
  line[size++] = '\r';
  line[size++] = '\n';
  if ((size_t)Serial.availableForWrite() < size) {
    lines_dropped++;
    return;
  }
  Serial.write((const uint8_t*)line, size);
  lines_dropped = 0;
}

static void dbg_message(const char* msg) {
  dbg_timestamp();
  logging.println(msg);
}

void setInverterAllowsContactorClosing(bool state) {
  // AlwaysClosed and LockAfterFirstClose modes: Keep contactors always closed
  if (user_selected_inverter_contactor_mode == inverter_contactor_mode_enum::AlwaysClosed ||
      user_selected_inverter_contactor_mode == inverter_contactor_mode_enum::LockAfterFirstClose) {
    datalayer.system.status.inverter_allows_contactor_closing = true;
    return;
  }

  // NoWorkaround mode: Normal operation
  if (state) {
    datalayer.system.status.inverter_allows_contactor_closing = true;
  } else {  // false, we want to open contactors
    datalayer.system.status.inverter_allows_contactor_closing = false;
  }
}

/* https://en.wikipedia.org/wiki/Consistent_Overhead_Byte_Stuffing#Encoding_examples */

static void null_stuffer(uint8_t* lfc, int len) {
  int last_null_byte = 0;
  for (int i = 0; i < len; i++) {
    if (lfc[i] == '\0') {
      lfc[last_null_byte] = (uint8_t)(i - last_null_byte);
      last_null_byte = i;
    }
  }
}

static void send_kostal(uint8_t* frame, int len) {
  log_frame_usb(frame, len, "TX");
  Serial2.write(frame, len);
}

static uint8_t calculate_kostal_crc(byte* lfc, int len) {
  unsigned int sum = 0;
  if (lfc[0] != 0) {
    logging.printf("WARNING: first byte should be 0, but is 0x%02x\n", lfc[0]);
  }
  for (int i = 1; i < len; i++) {
    sum += lfc[i];
  }
  return (uint8_t)(-sum & 0xff);
}

bool KostalInverterProtocol::check_kostal_frame_crc(int len) {
  unsigned int sum = 0;
  int zeropointer = RS485_RXFRAME[0];
  int last_zero = 0;
  for (int i = 1; i < len - 2; ++i) {
    if (i == zeropointer + last_zero) {
      zeropointer = RS485_RXFRAME[i];
      last_zero = i;
      RS485_RXFRAME[i] = 0x00;
    }
    sum += RS485_RXFRAME[i];
  }

  if ((-sum & 0xff) == (RS485_RXFRAME[len - 2] & 0xff)) {
    return (true);
  } else {
    return (false);
  }
}

void KostalInverterProtocol::update_values() {

  // Calculate average temperature (used in multiple places)
  average_temperature_dC = ((datalayer.aggregate.temperature_max_dC + datalayer.aggregate.temperature_min_dC) / 2);
  if (datalayer.aggregate.temperature_min_dC < 0) {
    average_temperature_dC = 0;
  }

  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.voltage_dV / 10, 6);  // Confirmed OK mapping
  float2frame(CYCLIC_DATA, (float)average_temperature_dC / 10, 14);

  // Max discharge and charge currents
  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.max_discharge_current_dA / 10, 26);

  // When SoC is 100%, drop down allowed charge current.
  if ((datalayer.aggregate.reported_soc / 100) < 100) {
    float2frame(CYCLIC_DATA, (float)datalayer.aggregate.max_charge_current_dA / 10, 34);
  } else {
    float2frame(CYCLIC_DATA, 0.0, 34);
  }

  float2frame(BATTERY_INFO, (float)datalayer.aggregate.max_design_voltage_dV / 10, 6);

  // Max voltage is always sent
  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.max_design_voltage_dV / 10, 10);

  // Battery capacity in Ah, carried by both frames and read back as "Nameplate Charge
  // Capacity". The inverter derives its nameplate energy as this capacity times the voltage
  // in BATTERY_INFO bytes 6-9, so referencing the capacity to that same voltage makes the
  // reported energy equal the pack energy. Uses the reported capacity to stay consistent
  // with the SOC we send, which is the scaled one.
  if (datalayer.aggregate.max_design_voltage_dV > 0) {
    float capacity_Ah =
        (float)datalayer.aggregate.reported_total_capacity_Wh / ((float)datalayer.aggregate.max_design_voltage_dV / 10);
    float2frame(BATTERY_INFO, capacity_Ah, 18);
    float2frame(CYCLIC_DATA, capacity_Ah, 30);
  }

  // State of health, uint8 percent. Confirmed by probing bytes 35-37 with 100/80/60: the
  // inverter read back 100, so byte 35 carries it and 36-37 are something else.
  BATTERY_INFO[35] = (uint8_t)std::min(datalayer.aggregate.soh_pptt / 100, 100);

  //Only perform this operation when Shunt is in used and set to BMW SBOX
  if (user_selected_shunt_type == ShuntType::BmwSbox) {
    float2frame(CYCLIC_DATA, (float)(datalayer.shunt.measured_amperage_mA / 100) / 10, 18);
    float2frame(CYCLIC_DATA, (float)(datalayer.shunt.measured_avg1S_amperage_mA / 100) / 10, 22);

    if (datalayer.shunt.contactors_engaged) {
      CYCLIC_DATA[59] = 0;
    } else {
      CYCLIC_DATA[59] = 2;
    }

    if (datalayer.shunt.precharging || datalayer.shunt.contactors_engaged) {
      CYCLIC_DATA[56] = 1;
      float2frame(CYCLIC_DATA, (float)datalayer.aggregate.max_discharge_current_dA / 10,
                  26);  // Maximum discharge current
      float2frame(CYCLIC_DATA, (float)datalayer.aggregate.max_charge_current_dA / 10,
                  34);  // Maximum charge current
    } else {
      CYCLIC_DATA[56] = 0;
      float2frame(CYCLIC_DATA, 0.0, 26);
      float2frame(CYCLIC_DATA, 0.0, 34);
    }
  } else {
    if (digitalRead(SECONDARY_CONTACTOR_PIN) == LOW && datalayer.system.status.inverter_allows_contactor_closing) {
      // Contactors closed - send actual current
      float2frame(CYCLIC_DATA, (float)datalayer.aggregate.current_dA / 10, 18);  // Last current
      float2frame(CYCLIC_DATA, (float)datalayer.aggregate.current_dA / 10, 22);  // Avg current(1s)
      CYCLIC_DATA[56] = 1;
      CYCLIC_DATA[57] = 0x02;
      CYCLIC_DATA[59] = 0x01;
    } else {
      // Contactors open - send 0 current
      float2frame(CYCLIC_DATA, 0.0, 18);  // Last current - 0
      float2frame(CYCLIC_DATA, 0.0, 22);  // Avg current(1s) - 0
      CYCLIC_DATA[56] = 1;
      CYCLIC_DATA[57] = 0x03;
      CYCLIC_DATA[59] = 0x02;
    }
  }

  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.temperature_max_dC / 10, 38);
  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.temperature_min_dC / 10, 42);

  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.cell_max_voltage_mV / 1000, 46);
  float2frame(CYCLIC_DATA, (float)datalayer.aggregate.cell_min_voltage_mV / 1000, 50);

  // SOC handling: Add 3% for first 5 minutes after battery info is sent
  uint16_t adjusted_soc = datalayer.aggregate.reported_soc / 100;
  if (startupMillis != 0 && (millis() - startupMillis) < 300000) {  // First 5 minutes (300000 ms)
    adjusted_soc += 3;
    if (adjusted_soc > 100) {
      adjusted_soc = 100;  // Cap at 100%
    }
  }
  CYCLIC_DATA[58] = (uint8_t)adjusted_soc;

  register_content_ok = true;

  if (reset_state == ResetState::OFFLINE) {
    // We are the silent part, so this must not raise the inverter missing error
    incoming_message_counter = RS485_HEALTHY;
  }

  if (incoming_message_counter > 0) {
    incoming_message_counter--;
  }

  if (incoming_message_counter == 0) {
    set_event(EVENT_MODBUS_INVERTER_MISSING, 0);
  } else {
    clear_event(EVENT_MODBUS_INVERTER_MISSING);
  }
}

void KostalInverterProtocol::request_reset(uint16_t offline_s) {
  reset_request_s = offline_s;
}

void KostalInverterProtocol::end_reset_pause() {
  // Leave the pause alone if someone else asked for it, or if the equipment stop was used meanwhile
  if (reset_owns_pause && !datalayer.system.info.equipment_stop_active) {
    setBatteryPause(false, false, EquipmentStop::UNCHANGED, false);
  }
  reset_owns_pause = false;
}

/* Inverter reset. The inverter sometimes hangs while connecting to the battery and only recovers once the
   battery has been gone for a while. This gives it that without a power cut, so the batteries keep running:
   pause, open the secondary contactor (GPIO33) at low current, as when the inverter itself asks for open, stay
   silent on RS485, then start over as after a boot. inverter_allows_contactor_closing is left alone, so the
   batteries stay connected behind that contactor.
   Returns true while silent, when nothing may be received or answered. */
bool KostalInverterProtocol::handle_reset() {
  const unsigned long now = millis();
  const uint16_t request_s = reset_request_s.exchange(0);

  switch (reset_state) {
    case ResetState::IDLE:
      if (request_s == 0) {
        return false;
      }
      if (datalayer.system.status.bms_reset_status != BMS_RESET_IDLE) {
        dbg_message("Inverter reset ignored, a BMS reset is ongoing");
        return false;
      }
      logging.printf("Inverter reset: requested, %u s offline\n", request_s);
      reset_offline_ms = request_s * 1000UL;
      reset_owns_pause = !emulator_pause_request_ON;
      if (reset_owns_pause) {
        setBatteryPause(true, false, EquipmentStop::UNCHANGED, false);
      }
      reset_state = ResetState::WAIT_FOR_LOW_CURRENT;
      reset_state_start = now;
      return false;

    case ResetState::WAIT_FOR_LOW_CURRENT:
      if (now - reset_state_start < RESET_PAUSE_MIN_MS) {
        return false;
      }
      if (std::abs((int)datalayer.aggregate.current_dA) >= RESET_MAX_CURRENT_dA) {
        if (now - reset_state_start >= RESET_PAUSE_TIMEOUT_MS) {
          dbg_message("Inverter reset aborted, still current on the battery");
          end_reset_pause();
          reset_state = ResetState::IDLE;
        }
        return false;
      }
      // Both timers would close GPIO33 again
      startupTimerActive = false;
      contactorcloseTimerActive = false;
      if (!contactor_control_enabled) {  // With GPIO contactor control this pin can be the negative contactor
        digitalWrite(SECONDARY_CONTACTOR_PIN, HIGH);
        dbg_message("GPIO33 -> HIGH (Inverter reset)");
      }
      dbg_message("Inverter reset: RS485 silent");
      reset_state = ResetState::OFFLINE;
      reset_state_start = now;
      return true;

    case ResetState::OFFLINE:
      if (now - reset_state_start < reset_offline_ms) {
        return true;
      }
      // Start over as after a boot. GPIO33 closes again by the timer that the battery info request starts.
      info_sent = false;
      startupMillis = 0;
      f2_startup_count = 0;
      rx_index = 0;
      CYCLIC_DATA[61] = 0x01;  // First frame
      incoming_message_counter = RESET_RECONNECT_GRACE;
      end_reset_pause();
      reset_state = ResetState::IDLE;
      dbg_message("Inverter reset: RS485 active again");
      return false;
  }
  return false;
}

void KostalInverterProtocol::receive()  // Runs as fast as possible to handle the serial stream
{
  currentMillis = millis();

  if (handle_reset()) {
    while (Serial2.available()) {
      Serial2.read();
    }
    rx_index = 0;
    return;
  }

  // Auto-reset startupTimerActive after 30 seconds
  if (startupTimerActive && (millis() - startupTimerStart >= 30000)) {
    digitalWrite(SECONDARY_CONTACTOR_PIN, LOW);
    dbg_message("GPIO33 -> LOW (Startup timer ended after 30 sec)");
    setInverterAllowsContactorClosing(true);
    dbg_message("inverter_allows_contactor_closing -> true (Startup timer ended after 30 sec)");
    startupTimerActive = false;
  }

  // Auto-reset contactorcloseTimerActive after 5 seconds
  if (contactorcloseTimerActive && (millis() - contactorcloseTimerStart >= 5000)) {
    digitalWrite(SECONDARY_CONTACTOR_PIN, LOW);
    dbg_message("GPIO33 -> LOW (Contactor close timer ended after 5 sec)");
    setInverterAllowsContactorClosing(true);
    dbg_message("inverter_allows_contactor_closing -> true (Contactor close timer ended after 5 sec)");
    contactorcloseTimerActive = false;
  }
  if (datalayer.system.status.dc_bus_live & !contactorMillis) {
    contactorMillis = currentMillis;
  }
  if ((currentMillis - contactorMillis >= INTERVAL_2_S) && !RX_allow) {
    dbg_message("RX_allow -> true");
    RX_allow = true;
  }

  if (Serial2.available()) {
    RS485_RXFRAME[rx_index] = Serial2.read();
    if (RX_allow) {
      rx_index++;
      if (RS485_RXFRAME[rx_index - 1] == 0x00) {
        log_frame_usb(RS485_RXFRAME, rx_index, "RX");
        if ((rx_index > 9) && register_content_ok) {
          if (check_kostal_frame_crc(rx_index)) {
            incoming_message_counter = RS485_HEALTHY;
            if (!inverter_detected) {
              inverter_detected = true;
              set_event(EVENT_MODBUS_INVERTER_DETECTED, 1);
            }

            if (RS485_RXFRAME[1] == 'c' && info_sent) {
              if (RS485_RXFRAME[6] == 0x47) {
                // Set time function - Do nothing.
                send_kostal(ACK_FRAME, 8);  // ACK
              }
              if (RS485_RXFRAME[6] == 0x5E) {
                // Set State function
                if (RS485_RXFRAME[7] == 0x00) {
                  // Allow contactor closing request received - start timer immediately if not already running
                  if (!contactorcloseTimerActive) {
                    contactorcloseTimerStart = millis();
                    contactorcloseTimerActive = true;
                    dbg_message("contactor close timer start (5 sec)");
                  } else {
                    dbg_message("contactor close timer already running - ignoring duplicate message");
                  }
                  send_kostal(ACK_FRAME, 8);  // ACK
                } else if (RS485_RXFRAME[7] == 0x04) {
                  // contactor open STATE, ACK sent
                  digitalWrite(SECONDARY_CONTACTOR_PIN, HIGH);
                  dbg_message("GPIO33 -> HIGH (Contactor open)");
                  send_kostal(ACK_FRAME, 8);  // ACK
                } else if (RS485_RXFRAME[7] == 0xFF) {
                  // no ACK sent
                  send_kostal(ACK_FRAME, 8);  // ACK
                } else {
                  // Battery deep sleep?
                  send_kostal(ACK_FRAME, 8);  // ACK
                }
              }
            } else if (RS485_RXFRAME[1] == 'b') {
              if (RS485_RXFRAME[6] == 0x50) {
                //Reverse polarity, do nothing
              } else {
                int code = RS485_RXFRAME[6] + RS485_RXFRAME[7] * 0x100;
                if (code == 0x44a && info_sent) {
                  //Send cyclic data
                  // NOTE: do NOT call battery->update_values() here. The core loop already runs it
                  // once per second; calling it again on every cyclic poll runs the battery's
                  // per-second logic ~twice as fast. No other inverter does this. The inverter reads
                  // the datalayer as refreshed by the core loop.
                  update_values();
                  if (f2_startup_count < 15) {
                    f2_startup_count++;
                  }

                  uint8_t tmpframe[64];  //copy values to prevent data manipulation during rewrite/crc calculation
                  memcpy(tmpframe, CYCLIC_DATA, 64);
                  tmpframe[62] = calculate_kostal_crc(tmpframe, 62);
                  null_stuffer(tmpframe, 64);
                  send_kostal(tmpframe, 64);
                  CYCLIC_DATA[61] = 0x00;
                }
                if (code == 0x84a) {
                  // Reset f2_startup_count when battery info is requested (inverter restart)
                  f2_startup_count = 0;
                  //Send  battery info
                  uint8_t tmpframe[40];  //copy values to prevent data manipulation during rewrite/crc calculation
                  memcpy(tmpframe, BATTERY_INFO, 40);
                  tmpframe[38] = calculate_kostal_crc(tmpframe, 38);
                  null_stuffer(tmpframe, 40);
                  send_kostal(tmpframe, 40);
                  info_sent = true;

                  if (!startupMillis) {
                    startupMillis = currentMillis;
                    // startuptimer run first time info sent.
                    startupTimerStart = millis();
                    startupTimerActive = true;
                    dbg_message("startupTimerActive -> true (20 sec timer start)");
                  }
                }
                if (code == 0x353 && info_sent) {
                  //Send  battery error/status
                  uint8_t tmpframe[9];  //copy values to prevent data manipulation during rewrite/crc calculation
                  memcpy(tmpframe, STATUS_FRAME, 9);
                  tmpframe[7] = calculate_kostal_crc(tmpframe, 7);
                  null_stuffer(tmpframe, 9);
                  send_kostal(tmpframe, 9);
                }
              }
            }
          } else {
            log_frame_usb(nullptr, 0, "RX CRC error");
          }
          rx_index = 0;
        }
        rx_index = 0;
      }
    }
    if (rx_index >= 299) {
      rx_index = 0;
    }
  }
}

bool KostalInverterProtocol::setup(void) {  // Performs one time setup at startup
  setInverterAllowsContactorClosing(false);
  dbg_message("inverter_allows_contactor_closing -> false");

  pinMode(SECONDARY_CONTACTOR_PIN, OUTPUT);
  digitalWrite(SECONDARY_CONTACTOR_PIN, LOW);  // start LOW

  auto rx_pin = esp32hal->RS485_RX_PIN();
  auto tx_pin = esp32hal->RS485_TX_PIN();

  if (!esp32hal->alloc_pins(Name, rx_pin, tx_pin)) {
    return false;
  }

  Serial2.begin(baud_rate(), SERIAL_8N1, rx_pin, tx_pin);

  return true;
}
