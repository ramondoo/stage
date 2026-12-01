#include "IStage.h"

#include <cmath>
#include <utility>

namespace af {

SimulatedStage::SimulatedStage(double z0)
    : pos_(std::make_shared<std::atomic<double>>(z0)) {}

void SimulatedStage::moveTo(double z) {
    pos_->store(z, std::memory_order_relaxed);
}

double SimulatedStage::position() const {
    return pos_->load(std::memory_order_relaxed);
}

std::shared_ptr<std::atomic<double>> SimulatedStage::positionRef() const {
    return pos_;
}


}  // namespace af
