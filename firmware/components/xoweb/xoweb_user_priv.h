#pragma once
/* /api/user handlers shared by the station server and the user AP server (V2-06). Target only. */
#include "esp_err.h"
#include "esp_http_server.h"
#include "xoweb_req.h"

/* GET/PUT /api/user. Uses a small stack buffer, so the station server need not take its shared document buffer. */
esp_err_t xoweb_user_route(httpd_req_t *req, xoweb_route_t route);
/* The embedded page assets: index (GET /), manifest and icon (V2-09b). Any other route answers 404. */
esp_err_t xoweb_send_asset(httpd_req_t *req, xoweb_route_t route);
/* A port 80 request from a user AP client: user AP table only (page assets, status, /api/user), else 404. */
esp_err_t xoweb_user_ap_route(httpd_req_t *req);
/* A port 80 request from a setup network client (V2-13, ADR 0034): setup table only (page, scan list, save);
 * any other GET is answered 302 to the page so phones show it, anything else 404. */
esp_err_t xoweb_portal_route(httpd_req_t *req);
