#include "rudra/core/corner_track.hpp"
#include <iostream>
int main() {
    int cells;
    while (std::cin >> cells) {
        if (cells < 0 || cells > 40) return 2;
        rudra::MotionSupport s{cells};
        std::cout << s.low() << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
