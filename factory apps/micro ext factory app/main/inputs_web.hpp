/**
 * @file inputs_web.hpp
 * @brief Web paths of the micro ext factory app: the input table, the sensor supplies and the sender ranges.
 *
 * - GET  /api/inputs: table in force, see writeInputTableJson().
 * - POST /api/inputs: {"inputs":{"sender_a":false},"supplies":{"sensor_1":true}} changes the named switches at once, in
 *   RAM. {"action":"save"} stores the table in NVS, {"action":"reload"} goes back to the stored one. The reply is the
 *   table in force.
 * - POST /api/sender_range: {"sender":"sender_a","mode":"auto"}, mode is auto, low or high. Not stored.
 *
 * A request with an unknown name or a wrong type is refused with an error 400, and nothing is changed.
 */

#pragma once

#include <array>

#include "esp_http_server.h"
#include "ext_board.hpp"

namespace vx::ext_factory
{
    inline constexpr int INPUT_ROUTE_COUNT = 3;

    /**
     * @brief Lists the web paths, for FactoryConfig::appRoutes.
     * @param[in] board Board that the paths read and change. Must stay valid for the life of the web server.
     * @return The paths. Their handlers run in the web server task.
     */
    std::array<httpd_uri_t, INPUT_ROUTE_COUNT> makeInputRoutes(ext::ExtBoard &board);
}
