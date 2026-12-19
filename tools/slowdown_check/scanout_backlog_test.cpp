#include "runtime/gs/scanout_backlog.h"
#include <cassert>

int main() {
    reo::graphics::ScanoutBacklog queue;
    assert(!queue.retire(10, 11));
    assert(!queue.retire(13, 10));
    assert(!queue.retire(14, 11));
    assert(!queue.retire(15, 13));
    assert(!queue.retire(16, 14));
    assert(queue.retire(18, 15));
    assert(queue.retire(20, 16));
    assert(!queue.canRetire());
    assert(!queue.retire(22, 17));
    assert(queue.canRetire());
    assert(queue.retire(23, 18));
    assert(!queue.retire(24, 22));
    queue = {};
    assert(!queue.retire(26, 23));
}
