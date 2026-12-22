#pragma once

bool beginW5500(int miso, int mosi, int sck, int cs, int interruptPin, int clockMHz, int spiHost);
bool readW5500Link(bool &up);
