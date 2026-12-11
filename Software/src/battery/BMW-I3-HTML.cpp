#include "BMW-I3-HTML.h"
#include "BMW-I3-BATTERY.h"

// Helper function for safe array access
static const char* safeArrayAccess(const char* const arr[], size_t arrSize, int idx) {
  if (idx >= 0 && static_cast<size_t>(idx) < arrSize) {
    return arr[idx];
  }
  return "Unknown";
}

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
  content +=
      "<h4>Balancing status: " + String(safeArrayAccess(balancingText, 16, batt.ST_balancing_status())) + "</h4>";
  content += "<h4>Charge abort request: " + String(batt.get_abort_charging_string()) + "</h4>";
#ifndef SMALL_FLASH_DEVICE
  content += "<h4>Internal resistance: " + String(batt.pack_resistance_mOhm()) + " m\u03a9</h4>";
  content += "<h4>SOC Havrla: " + String(batt.SOC_havrla() / 100.0f, 1) + " %</h4>";
  content += "<h4>Contactor release (SME 0xDD61): ";
  if (!batt.contactor_release_read()) {
    content += "Not read yet";
  } else if (batt.contactor_release_nrc()) {
    content += "Negative response 0x" + String(batt.contactor_release_nrc(), HEX);
  } else {
    char hex[4];
    snprintf(hex, sizeof(hex), "%02X", batt.contactor_release_value());
    content += hex;
  }
  content += "</h4>";
#endif  // SMALL_FLASH_DEVICE

  return content;
}

#ifndef SMALL_FLASH_DEVICE
// BMW codes are shown as raw 6-digit hex and matched against bmw_i3_dtc.json by their decimal code
String BmwI3HtmlRenderer::get_dtc_html() {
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
// record to 0xDDC9 and 0xDDC8 and counted one up in 0xDDC6. Returns false for the PIDs whose layout
// is not known, which are then shown as raw bytes only.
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
      out += any ? " (newest first)" : "none recorded";
      return true;
    }
    case 0xDDC8:  // the last 5 values, newest first, 0.01 %
      for (uint8_t i = 0; i + 2 <= n; i += 2) {
        out += (i ? " / " : "") + String((((uint16_t)d[i] << 8) | d[i + 1]) / 100.0f, 2);
      }
      out += " % (newest first)";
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

// The balancing history gets a panel of its own, above the Start/Stop Balancing button. Read and
// Erase DTC come before it (own build button order) and stay under the DTC table.
String BmwI3HtmlRenderer::get_command_prefix_html(const char* identifier) {
  String content;
  if (strcmp(identifier, "startBalancing") == 0 || strcmp(identifier, "endBalancing") == 0) {
    content.reserve(3072);
    content += "</div><div class='battery-panel'><h3>Balancing</h3>";
    const String session = batt.balancing_session_text();
    if (session.length()) {
      content += "<h4>Last balancing session: " + session + "</h4>";
    }
    content += "<h4>Cell delta now: " + String(batt.cell_delta_mV()) + " mV</h4>";
    content +=
        "<p style='color:#bbb;'>Balancing history from the BMS, read after startup, after offline balancing "
        "and every 5 minutes.</p>";
    char hex[8];
    for (uint8_t i = 0; i < BmwI3Battery::SYM_DID_COUNT; i++) {
      const BmwI3Battery::SymDidRead& r = batt.sym_read(i);
      snprintf(hex, sizeof(hex), "%04X", r.did);
      content += "<h4>" + String(r.name) + " 0x" + String(hex) + ": ";
      if (r.read_ms == 0) {
        content += r.asked ? "No answer" : "Not read yet";
      } else if (r.nrc) {
        snprintf(hex, sizeof(hex), "%02X", r.nrc);
        content += "Negative response 0x" + String(hex);
      } else {
        // Decoded value where the layout is known, with the raw bytes below it to check against
        const bool decoded = decode_sym_did(content, r.did, r.data, r.stored);
        if (decoded && r.did == 0xDDC6) {  // the class counts themselves tell little, only their sum is shown
          content += "</h4>";
          continue;
        }
        content += decoded ? "</h4><p style='margin:0 0 .6em;color:#999;font-size:.85em;'>" : "";
        content += "<span style='font-family:monospace;'>";
        for (uint8_t j = 0; j < r.stored; j++) {
          snprintf(hex, sizeof(hex), "%02X ", r.data[j]);
          content += hex;
        }
        content += "</span>(" + String(r.length) + " bytes";
        if (r.stored < r.length) {
          content += ", first " + String(r.stored) + " shown";
        }
        content += ", " + String((millis() - r.read_ms) / 1000) + " s ago)";
        content += decoded ? "</p>" : "</h4>";
        continue;
      }
      content += "</h4>";
    }
    // UDS console: any read request to the BMS, the answer polled until it is in
    content +=
        "<h4>UDS request (hex): <input id='udsIn' value='22 DD 61' size='16'> "
        "<button onclick='udsSend()'>Send</button></h4>"
        "<p style='color:#bbb;'>Read only: 22, 19, 31 03, 10 01, 10 03, 3E 00</p>"
        "<pre id='udsOut' style='white-space:pre-wrap;'></pre>"
        "<script>function udsSend(){var b=new URLSearchParams(location.search).get('battery')||'1',"
        "o=document.getElementById('udsOut'),n=0;"
        "function p(){fetch('/udsResponse?battery='+b).then(function(r){return r.text()}).then(function(t){"
        "o.textContent=t;if(/^(Queued|Waiting)/.test(t)&&++n<20)setTimeout(p,700)})}"
        "o.textContent='Sending...';"
        "fetch('/udsRequest?battery='+b+'&data='+encodeURIComponent(document.getElementById('udsIn').value),"
        "{method:'PUT'}).then(function(r){return r.text().then(function(t){o.textContent=t;"
        "if(r.ok)setTimeout(p,700)})})}</script>";
  }
  return content;
}
#endif  // SMALL_FLASH_DEVICE
