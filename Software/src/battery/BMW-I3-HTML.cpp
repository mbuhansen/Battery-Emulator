#include "BMW-I3-HTML.h"
#include "BMW-I3-BATTERY.h"

// Helper function for safe array access
static const char* safeArrayAccess(const char* const arr[], size_t arrSize, int idx) {
  if (idx >= 0 && static_cast<size_t>(idx) < arrSize) {
    return arr[idx];
  }
  return "Unknown";
}

static const char* balancingText[16] = {"Not requested",
                                        "Requested",
                                        "Starting",
                                        "Executing",
                                        "4",
                                        "5",
                                        "6",
                                        "7",
                                        "8",
                                        "9",
                                        "10",
                                        "11",
                                        "12",
                                        "13",
                                        "14",
                                        "15"};

String BmwI3HtmlRenderer::get_status_html() {
  String content;
#ifndef SMALL_FLASH_DEVICE
  if (batt.crash_flag_active()) {
    content +=
        "<h4 style='color:#ff5252;'>SME crash flag active (DTC 21F0A3): the high voltage battery stays disabled "
        "until the flag is cleared</h4>";
  }
#endif

  content += "<h4>SOC raw: " + String(batt.SOC_raw()) + "</h4>";
  content += "<h4>SOC dash: " + String(batt.SOC_dash()) + "</h4>";
  content += "<h4>SOC OBD2: " + String(batt.SOC_OBD2()) + "</h4>";
  static const char* statusText[16] = {
      "Not evaluated", "OK", "Error!", "Invalid signal", "", "", "", "", "", "", "", "", "", "", "", ""};
  content += "<h4>Interlock: " + String(safeArrayAccess(statusText, 16, batt.ST_interlock())) + "</h4>";
  content += "<h4>Isolation external: " + String(safeArrayAccess(statusText, 16, batt.ST_iso_ext())) + "</h4>";
  content += "<h4>Isolation internal: " + String(safeArrayAccess(statusText, 16, batt.ST_iso_int())) + "</h4>";
  content += "<h4>Isolation: " + String(safeArrayAccess(statusText, 16, batt.ST_isolation())) + "</h4>";
  content += "<h4>Cooling valve: " + String(safeArrayAccess(statusText, 16, batt.ST_valve_cooling())) + "</h4>";
  content += "<h4>Emergency: " + String(safeArrayAccess(statusText, 16, batt.ST_EMG())) + "</h4>";
  static const char* prechargeText[16] = {"Not evaluated",
                                          "Not active, closing not blocked",
                                          "Error precharge blocked",
                                          "Invalid signal",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          "",
                                          ""};
  content += "<h4>Precharge: " + String(safeArrayAccess(prechargeText, 16, batt.ST_precharge())) +
             "</h4>";  //Still unclear of enum
  static const char* DCSWText[16] = {"Contactors open",
                                     "Precharge ongoing",
                                     "Contactors engaged",
                                     "Invalid signal",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     ""};
  content += "<h4>Contactor status: " + String(safeArrayAccess(DCSWText, 16, batt.ST_DCSW())) + "</h4>";
  content += "<h4>Contactor watchdog: " + String(batt.get_contactor_watchdog_string()) +
             " (attempts: " + String(batt.contactor_recovery_attempt_count()) + ")</h4>";
  static const char* contText[16] = {"Contactors OK",
                                     "One contactor welded!",
                                     "Two contactors welded!",
                                     "Invalid signal",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     "",
                                     ""};
  content += "<h4>Contactor weld: " + String(safeArrayAccess(contText, 16, batt.ST_WELD())) + "</h4>";
  static const char* valveText[16] = {"OK",
                                      "Short circuit to GND",
                                      "Short circuit to 12V",
                                      "Line break",
                                      "",
                                      "",
                                      "Driver error",
                                      "",
                                      "",
                                      "",
                                      "",
                                      "",
                                      "Stuck",
                                      "Stuck",
                                      "",
                                      "Invalid Signal"};
  content +=
      "<h4>Cold shutoff valve: " + String(safeArrayAccess(valveText, 16, batt.ST_cold_shutoff_valve())) + "</h4>";
#ifdef SMALL_FLASH_DEVICE  // the other builds show it in the Balancing panel
  content +=
      "<h4>Balancing status: " + String(safeArrayAccess(balancingText, 16, batt.ST_balancing_status())) + "</h4>";
#endif
  content += "<h4>Charge abort request: " + String(batt.get_abort_charging_string()) + "</h4>";
#ifndef SMALL_FLASH_DEVICE
  content += "<h4>Internal resistance: " + String(batt.pack_resistance_mOhm()) + " m\u03a9</h4>";
  content += "<h4>SOC Havrla: " + String(batt.SOC_havrla() / 100.0f, 1) + " %</h4>";
#endif  // SMALL_FLASH_DEVICE

  return content;
}

#ifndef SMALL_FLASH_DEVICE
// BMW codes are shown as raw 6-digit hex and matched against bmw_i3_dtc.json by their decimal code
String BmwI3HtmlRenderer::get_dtc_html() {
  if (batt.dtc_reread_pending()) {  // the page reloads until the DTC read after Erase DTC is done
    return "<h4 style='margin:20px auto 0;width:fit-content;color:#27b06c;border-bottom:2px solid #27b06c;"
           "padding-bottom:5px;'>&#128295; Diagnostic Trouble Codes</h4>"
           "<p style='color:#bbb;'>Reading DTCs after erase&hellip;</p>"
           "<script>setTimeout(function(){location.reload();},3000);</script>";
  }
  return render_dtc_section_html(batt.dtc_data(), "bmw_i3_dtc.json", false);
}
#endif  // SMALL_FLASH_DEVICE

#ifndef SMALL_FLASH_DEVICE
static uint32_t be32(const uint8_t* d) {
  return ((uint32_t)d[0] << 24) | ((uint32_t)d[1] << 16) | ((uint32_t)d[2] << 8) | d[3];
}

static void add_duration(String& out, uint32_t seconds) {
  if (seconds < 3600) {
    out += String(seconds / 60) + " min";
  } else {
    out += String(seconds / 3600) + " h " + String((seconds % 3600) / 60) + " min";
  }
}

// Layouts worked out by comparing reads before and after an offline balancing: one balancing added a
// record to 0xDDC9 and 0xDDC8 and counted one up in 0xDDC6. Returns false when the answer does not fit.
static bool decode_sym_did(String& out, uint16_t did, const uint8_t* d, uint8_t n) {
  switch (did) {
    case 0xDDC9: {  // 5 records, newest first: uint32 duration s, uint32 SME time s, flag
      bool any = false;
      for (uint8_t i = 0; i + 9 <= n; i += 9) {
        const uint32_t seconds = be32(&d[i]);
        if (seconds == 0 && be32(&d[i + 4]) == 0) {
          continue;
        }
        out += any ? ", " : "";
        add_duration(out, seconds);
        any = true;
      }
      out += any ? "" : "none recorded";
      return true;
    }
    case 0xDDC8:  // the last 5 values, newest first, 0.01 %
      for (uint8_t i = 0; i + 2 <= n; i += 2) {
        out += (i ? " / " : "") + String((((uint16_t)d[i] << 8) | d[i + 1]) / 100.0f, 2);
      }
      out += " %";
      return true;
    case 0xDDC6: {  // lifetime count per duration class (one uint16, then uint32): their sum
      if (n < 2) {
        return false;
      }
      uint32_t total = ((uint16_t)d[0] << 8) | d[1];
      for (uint8_t i = 2; i + 4 <= n; i += 4) {
        total += be32(&d[i]);
      }
      out += String(total);
      return true;
    }
    default:
      return false;
  }
}

// TEST BUILD: the raw answers that may hold the SME's own time, next to the time sent in 0x328
static void add_seconds(String& out, uint32_t seconds) {
  out += String(seconds) + " s (" + String(seconds / 31557600.0f, 2) + " years)";
}

static String sme_time_html(BmwI3Battery& batt) {
  String out = "</div><div class='battery-panel'><h3>SME time (test)</h3>";
  out +=
      "<p>Read after startup, after Stop Balancing and after Read DTC. It can take a few minutes, reload the page.</p>";
  out += "<h4>0x328 clock at startup</h4><p>System time read from the SME: ";
  add_seconds(out, batt.clock_read_system_time());
  out += "<br>Newest balancing record: ";
  add_seconds(out, batt.clock_read_record_time());
  out += "<br>0x328 started at: ";
  add_seconds(out, batt.clock_started_at());
  out += "</p>";
  for (uint8_t i = 0; i < BmwI3Battery::SYM_DID_COUNT; i++) {
    const BmwI3Battery::SymDidRead& r = batt.sym_read(i);
    if (r.did != 0xDDC9 && i < BmwI3Battery::SYM_HISTORY_COUNT) {
      continue;
    }
    out += "<h4>" + String(r.did == 0xDDC9 ? "22 DD C9 (balancing records)" : r.name) + "</h4><p>";
    if (r.read_ms == 0) {
      out += r.asked ? "No answer</p>" : "Not read yet</p>";
      continue;
    }
    out += "Read " + String((millis() - r.read_ms) / 1000) + " s ago, 0x328 sent then: ";
    add_seconds(out, r.sent_s);
    if (r.nrc) {
      out += "<br>Refused, NRC 0x" + String(r.nrc, HEX) + "</p>";
      continue;
    }
    out += "<br>Raw, " + String(r.length) + " bytes: <span style='word-break:break-word;'>";
    for (uint8_t b = 0; b < r.stored; b++) {
      char hex[4];
      snprintf(hex, sizeof(hex), "%02X ", r.data[b]);
      out += hex;
    }
    out += "</span>";
    if (r.did == 0xDDC9) {
      for (uint8_t b = 0; b + 9 <= r.stored; b += 9) {
        out += "<br>Balanced " + String(be32(&r.data[b])) + " s, SME time ";
        add_seconds(out, be32(&r.data[b + 4]));
      }
    } else if (r.did == 0x1701 && r.stored >= 4) {
      out += "<br>As seconds: ";
      add_seconds(out, be32(r.data));
    } else if (r.did == BmwI3Battery::SYM_SNAPSHOT_21F28A) {
      // Snapshot DIDs come as <DID> <data>; a 17 01 in there may be the system time
      for (uint8_t b = 4; b + 6 <= r.stored; b++) {
        if (r.data[b] == 0x17 && r.data[b + 1] == 0x01) {
          out += "<br>17 01 found, as seconds: ";
          add_seconds(out, be32(&r.data[b + 2]));
        }
      }
    }
    out += "</p>";
  }
  return out;
}

// The balancing history gets a panel of its own, above the Start/Stop Balancing button.
String BmwI3HtmlRenderer::get_command_prefix_html(const char* identifier) {
  String content;
  if (strcmp(identifier, "startBalancing") == 0 || strcmp(identifier, "endBalancing") == 0) {
    content.reserve(7168);
    content += sme_time_html(batt);
    content += "</div><div class='battery-panel'><h3>Balancing</h3>";
    content += "<h4 style='margin-bottom:1.4em;'>Cell delta " +
               (!batt.cell_readings_frozen() ? String("now")
                : batt.minmax_age_known()
                    ? "(read in the CSC pause " + String(batt.minmax_age_min()) + " min ago, cells frozen)"
                    : String("(cells frozen, waiting for the first reading)")) +
               ": " + String(batt.cell_delta_mV()) + " mV</h4>";
    const String session = batt.balancing_session_text();
    if (session.length()) {
      content += "<h4>Last balancing session: " + session + "</h4>";
    }
    content +=
        "<h4>Balancing status: " + String(safeArrayAccess(balancingText, 16, batt.ST_balancing_status())) + "</h4>";
    const String online = batt.online_balancing_text();
    if (online.length()) {
      content += "<h4>Online balancing: " + online + "</h4>";
      if (batt.online_balancing_changing()) {
        content += "<script>setTimeout(function(){location.reload();},5000);</script>";
      }
    }
    // Balancing history from the SME, read after startup and after offline balancing
    for (uint8_t i = 0; i < BmwI3Battery::SYM_HISTORY_COUNT; i++) {
      const BmwI3Battery::SymDidRead& r = batt.sym_read(i);
      content += "<h4>" + String(r.name) + ": ";
      if (r.read_ms == 0) {
        content += r.asked ? "No answer" : "Not read yet";
      } else if (r.nrc || !decode_sym_did(content, r.did, r.data, r.stored)) {
        content += "No data";
      }
      content += "</h4>";
    }
  } else if (strcmp(identifier, "socCalibration") == 0) {
    // The (i) in the heading folds the help text out, also on touch screens
    content +=
        "</div><div class='battery-panel'><details><summary style='cursor:pointer;list-style:none;'>"
        "<h3 style='display:inline-block;'>SOC calibration <span title='When to use it' "
        "style='display:inline-block;width:1.3em;line-height:1.3em;border:1px solid;border-radius:50%;"
        "text-align:center;font-size:0.75em;'>i</span></h3></summary>"
        "<p><b>When to use it</b><br>Use this when the SOC clearly does not match the battery voltage, for example "
        "if it shows 0 % but the cell voltages say it should be about 60 %. Do not use it for small differences of "
        "a few percent.</p>"
        "<p><b>What happens</b><br>Power is set to 0 W and the contactors are opened. The battery then sets its SOC "
        "from the cell rest voltage. It takes about a minute, then the contactors may close again.</p>"
        "<p><b>For the best result</b><br>Let the battery rest without charging or discharging for a while first. "
        "The voltage is not accurate right after high power.</p></details>";
    content += "<h4>SOC (dash): " + String(batt.SOC_dash() / 100.0f, 1) + " %</h4>";
    const String cal = batt.soc_calibration_text();
    if (cal.length()) {
      content += "<h4>Last SOC calibration: " + cal + "</h4>";
    }
    if (batt.soc_calibration_running()) {
      content += "<script>setTimeout(function(){location.reload();},5000);</script>";
    }
  }
  return content;
}
#endif  // SMALL_FLASH_DEVICE
