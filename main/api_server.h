#pragma once

/*
 * Read-only HTTP API on port 80 of the board's Wi-Fi address.
 * It answers GET requests only and has no way to change anything on the board.
 */
void api_server_start(void);
