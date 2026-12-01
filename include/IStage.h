
#ifndef ALIGN_AUTOFOCUS_ISTAGE_H
#define ALIGN_AUTOFOCUS_ISTAGE_H

#include <atomic>
#include <memory>

namespace af {

struct IStage {                                  // 电动 z 轴台抽象接口
    virtual ~IStage() = default;                 // 虚析构，允许多态删除
    // 阻塞式绝对定位：返回时认为已到位。
    // 若厂商 SDK 是异步的，需在此内部加"到位轮询/回调"再返回。
    virtual void   moveTo(double z) = 0;         // 移动到绝对位置 z (µm)
    virtual double position() const = 0;         // 返回当前绝对位置 (µm)
};                                               // IStage 结束



// 模拟 z 轴：仅记录位置，无真实运动
class SimulatedStage : public IStage {
public:
    explicit SimulatedStage(double z0 = 0.0);
    void moveTo(double z) override;
    double position() const override;

    // 供模拟 FV 来源读取当前 z 位置
    std::shared_ptr<std::atomic<double>> positionRef() const;

private:
    std::shared_ptr<std::atomic<double>> pos_;
};


}  // namespace af

#endif  // ALIGN_AUTOFOCUS_ISTAGE_H
