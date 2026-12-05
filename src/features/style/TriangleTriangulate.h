#pragma once

#include <vector>

namespace triangleart {

struct TriPoint {
    double x = 0.0;
    double y = 0.0;
};

struct TriIndex {
    int a = 0;
    int b = 0;
    int c = 0;
};

std::vector<TriIndex> triangulateBowyer(const std::vector<TriPoint> &points,
                                        int width, int height);

std::vector<TriIndex> triangulateDelaunator(const std::vector<TriPoint> &points,
                                            int width, int height);

} // namespace triangleart
