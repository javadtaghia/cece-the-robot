#pragma once
// Loads a new program over Wi-Fi, so Cece can stay on battery. update_wifi.py
// sends it with the private CECE_UPDATE_KEY from secrets.h. The new program goes
// into the spare slot; the old one keeps running unless the whole file arrives.
#include <Update.h>
uint32_t restartAt = 0;

#ifdef CECE_UPDATE_KEY
esp_err_t updateHandler(httpd_req_t *req) {
  char key[80] = {}, md5[40] = {};
  if (httpd_req_get_hdr_value_str(req, "X-Cece-Update", key, sizeof(key)) != ESP_OK || strcmp(key, CECE_UPDATE_KEY))
    return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Not allowed.");
  if (httpd_req_get_hdr_value_str(req, "X-Cece-MD5", md5, sizeof(md5)) != ESP_OK || !Update.setMD5(md5))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing checksum.");
  if (servoWalking || servoActiveSocket || (talk != Talk::Idle && talk != Talk::NoKey && talk != Talk::Error))
    return unavailable(req, "Cece is busy. Stop talking and moving first.");
  if (!Update.begin(req->content_len)) return unavailable(req, Update.errorString());
  static uint8_t block[4096];
  for (size_t left = req->content_len; left;) {
    const int n = httpd_req_recv(req, (char *)block, min(left, sizeof(block)));
    if (n <= 0 || Update.write(block, n) != size_t(n)) { Update.abort(); return unavailable(req, "The update did not arrive whole. The old program is still in place."); }
    left -= n;
  }
  if (!Update.end()) return unavailable(req, Update.errorString());
  httpd_resp_sendstr(req, "Update stored. Restarting.");
  restartAt = (millis() + 800) | 1;
  return ESP_OK;
}
#endif
