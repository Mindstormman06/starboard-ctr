#pragma once

#include <iosfwd>

// Product metadata is available without a title, window or initialized GPU.
void WriteSm3dlProductInfo(std::ostream& output);
