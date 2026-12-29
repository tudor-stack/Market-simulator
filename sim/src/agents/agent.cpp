#include "si/sim/agents/agent.hpp"

namespace si::sim {

Agent make_agent(const StrategyParams& params,
                 std::uint32_t index,
                 Rng rng,
                 std::int64_t reference_price,
                 double maker_fee_bps) {
    return std::visit(
        [&](const auto& p) -> Agent {
            using P = std::decay_t<decltype(p)>;
            if constexpr (std::is_same_v<P, NoiseParams>) {
                return NoiseTrader(index, rng, reference_price, p);
            } else if constexpr (std::is_same_v<P, MarketMakerParams>) {
                return MarketMaker(index, rng, reference_price, p, maker_fee_bps);
            } else if constexpr (std::is_same_v<P, InformedParams>) {
                return InformedTrader(index, rng, reference_price, p);
            } else {
                return MomentumTrader(index, rng, reference_price, p);
            }
        },
        params);
}

}  // namespace si::sim
