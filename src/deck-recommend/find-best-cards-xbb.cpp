#include "deck-recommend/base-deck-recommend.h"

#include <bit>
#include <cmath>
#include <unordered_set>

// XBB：精确Top-K分支定界（上下文松弛 + 排序后缀上界 + 叶子精确评估）。
//
// 正确性只依赖一条引理：对每个卡组D及其规范上下文c（5人同色/同团或混合），
//   代理值 surrogate(c, D) >= 引擎值 getBestPermutation(D)，且每个结点的上界 >= 其下所有卡组的代理值。
// 叶子直接调用 getBestPermutation，因此结果值与引擎逐卡组评估完全一致；剪枝只用 "上界 <= 当前第K名"，
// 与第K名同值的卡组可能被剪掉（同值时的取舍与其他算法一样不做保证）。
//
// 每张卡在每个上下文里取乐观的 (综合力 p, 技能 s, 加成 b)。结点上界取下面两者的较小值：
//   - 盒界：已选值 + 后缀中按角色去重的 top-r 之和，代入单调的目标函数；
//   - 割界：在一个线性不等式 w·x <= W 下对连续化目标函数取最大（Score / Mysekai 目标，Bonus / Power 的次键）。
// 后缀按 w 降序排列，上界随起点单调不增，因此一旦某个起点被剪，后面的都可以整体跳过。

namespace {

// ---------------------------------------------------------------- 目标函数模型
struct XbbModel {
    bool multi = false, isAuto = false, challenge = false, hasEventPoint = false, cheerful = false;
    RecommendTarget target = RecommendTarget::Score;
    LiveSkillOrder order = LiveSkillOrder::average;
    std::vector<int> specific;
    double base = 0, r[6] = {0, 0, 0, 0, 0, 0}, rs[5] = {0, 0, 0, 0, 0};  // rs：前五个技能倍率升序
    std::optional<int> tmScoreUp, tmPower;
    double musicRate = 100;
    int ceiling = 5500000;
    int member = 5, pad = 0;
    double pCap = 1e18;
    double lowerBoundScoreUp = 0;
    // 割模型系数：R(=score/P) <= rho0 + rhoM*M + rhoX*max(0, X-M) + rhoS*sumS ; score <= P*R + cAdd
    // M 是队长技能上界，X 是全队最高技能上界。队长自由时 X == M，rhoX 一项为 0
    double rho0 = 0, rhoM = 0, rhoS = 0, rhoX = 0, cAdd = 0, lifeRate = 1.0;
    // 单人指定顺序且不是成员下标的排列：同一张卡可以占多个技能段，每一段都只能按最高技能估计
    bool soloAnySlot = false;

    void init(const MusicMeta& mm, int liveType, const DeckRecommendConfig& cfg, const MasterData& masterData,
              const EventConfig& eventConfig, int cardCount) {
        multi = Enums::LiveType::isMulti(liveType);
        isAuto = Enums::LiveType::isAuto(liveType);
        challenge = Enums::LiveType::isChallenge(liveType);
        cheerful = liveType == Enums::LiveType::cheerful_live;
        target = cfg.target;
        hasEventPoint = !challenge && target != RecommendTarget::Mysekai;
        order = cfg.liveSkillOrder;
        if (cfg.specificSkillOrder) specific = *cfg.specificSkillOrder;
        base = isAuto ? mm.base_score_auto : (multi ? mm.base_score + mm.fever_score * 0.5 : mm.base_score);
        const auto& sr = isAuto ? mm.skill_score_auto : (multi ? mm.skill_score_multi : mm.skill_score_solo);
        for (int i = 0; i < 6; ++i) r[i] = sr.at(i);
        for (int i = 0; i < 5; ++i) rs[i] = r[i];
        std::sort(rs, rs + 5);
        tmScoreUp = cfg.multiTeammateScoreUp;
        tmPower = cfg.multiTeammatePower;
        musicRate = mm.event_rate;
        ceiling = masterData.getEventScoreCeiling();
        member = cfg.member;
        if (challenge) member = std::min(member, cardCount);
        pad = 5 - member;
        if (eventConfig.eventType == Enums::EventType::world_bloom && masterData.getWorldBloomEventTurn(eventConfig.eventId) == 3)
            pCap = worldBloom3TotalPowerLimit;
        lowerBoundScoreUp = cfg.multiScoreUpLowerBound;
        // 与 EventCalculator::getEventPoint 的默认 life=1000 一致
        lifeRate = cheerful ? 1.15 + std::min(std::max(1000 / 5000., 0.1), 0.2) : 1.0;
        // score/P 关于 (M, sumS) 的线性上估
        double sum6 = 0;
        for (int i = 0; i < 6; ++i) sum6 += r[i];
        if (multi) {
            double act = tmPower ? 0.075 : 0.375;
            cAdd = tmPower ? 0.3 * *tmPower : 0.0;
            double selfCoef, otherConst = 0;  // rate <= base + self*selfCoef/100 + otherConst
            if (tmScoreUp && order == LiveSkillOrder::specific && specific.size() == 5) {
                // 指定顺序下自己和队友各占哪几段是确定的（与 liveScore 相同的划分），自己可以占不止一段
                double selfRate = r[5], otherRate = 0;
                for (int k = 0; k < 5; ++k) ((specific[k] == 0 || specific[k] >= 5) ? selfRate : otherRate) += r[k];
                selfCoef = selfRate;
                otherConst = *tmScoreUp * otherRate / 100.0;
            } else if (tmScoreUp) {
                selfCoef = r[5] + rs[4];
                otherConst = *tmScoreUp * (rs[1] + rs[2] + rs[3] + rs[4]) / 100.0;
            } else {
                selfCoef = sum6;
            }
            // self(Slive) <= (0.8 + 0.2*pad)*M + 0.2*sumS
            rho0 = 4 * (base + otherConst) + act;
            rhoM = 4 * selfCoef / 100.0 * (0.8 + 0.2 * pad);
            rhoS = 4 * selfCoef / 100.0 * 0.2;
        } else {
            // sum_k s_(k) r_(k) + lead*r5 <= X*(rs4 - rs3) + M*r5 + (sumS + pad*M)*rs3
            //                              = M*(rs4 - rs3 + r5) + (X - M)*(rs4 - rs3) + (sumS + pad*M)*rs3
            // 倍率最高的一段可能由技能高于队长的成员占用，所以这一项用 X 而不是 M
            rho0 = 4 * base;
            rhoM = 4 * (rs[4] - rs[3] + r[5] + pad * rs[3]) / 100.0;
            rhoS = 4 * rs[3] / 100.0;
            rhoX = 4 * (rs[4] - rs[3]) / 100.0;
            if (order == LiveSkillOrder::specific) {
                std::vector<char> seen(member, 0);
                bool permutation = int(specific.size()) == member;
                for (int idx : specific) {
                    if (idx < 0 || idx >= member || seen[idx]) permutation = false;
                    else seen[idx] = 1;
                }
                if (!permutation) {
                    // sum_k s_spec(k) r_k + lead*r5 <= X*sum5 + M*r5 = M*(sum5 + r5) + (X - M)*sum5
                    soloAnySlot = true;
                    double sum5 = sum6 - r[5];
                    rhoM = 4 * (sum5 + r[5]) / 100.0;
                    rhoS = 0;
                    rhoX = 4 * sum5 / 100.0;
                }
            }
        }
    }

    // 乐观输入下的Live分数。M=队长技能上界，sumS=成员技能之和，sk5=五个槽位技能降序（仅单人，含填充位）。
    // 与 LiveCalculator::getLiveDetailByDeck 对应
    int liveScore(double P, double M, double sumS, const double* sk5) const {
        double rate = base;
        double s5[5];
        double enc;
        if (multi) {
            double self = M + 0.2 * ((sumS - M) + pad * M);
            double other = tmScoreUp ? double(*tmScoreUp) : self;
            s5[0] = self;
            s5[1] = s5[2] = s5[3] = s5[4] = other;
            enc = self;
            if (order == LiveSkillOrder::specific && specific.size() == 5) {
                double t[5];
                for (int k = 0; k < 5; ++k) t[k] = (specific[k] == 0 || specific[k] >= 5) ? self : other;
                for (int k = 0; k < 5; ++k) rate += t[k] * r[k] / 100.;
                rate += enc * r[5] / 100.;
            } else if (order == LiveSkillOrder::best || order == LiveSkillOrder::specific) {
                std::sort(s5, s5 + 5);
                for (int k = 0; k < 5; ++k) rate += s5[k] * rs[k] / 100.;
                rate += enc * r[5] / 100.;
            } else if (order == LiveSkillOrder::worst) {
                std::sort(s5, s5 + 5, std::greater<>());
                for (int k = 0; k < 5; ++k) rate += s5[k] * rs[k] / 100.;
                rate += enc * r[5] / 100.;
            } else {
                double avg = 0;
                for (int k = 0; k < 5; ++k) avg += s5[k];
                avg /= 5;
                for (int k = 0; k < 5; ++k) rate += avg * r[k] / 100.;
                rate += enc * r[5] / 100.;
            }
        } else {
            enc = M;
            if (order == LiveSkillOrder::worst) {
                for (int k = 0; k < 5; ++k) rate += sk5[k] * rs[k] / 100.;  // 技能降序 × 倍率升序
            } else if (order == LiveSkillOrder::average) {
                double avg = 0;
                for (int k = 0; k < 5; ++k) avg += sk5[k];
                avg /= 5;
                for (int k = 0; k < 5; ++k) rate += avg * r[k] / 100.;
            } else if (soloAnySlot) {  // 每一段都可能是最高技能
                for (int k = 0; k < 5; ++k) rate += sk5[0] * r[k] / 100.;
            } else {  // best，以及specific的上界
                for (int k = 0; k < 5; ++k) rate += sk5[4 - k] * rs[k] / 100.;
            }
            rate += enc * r[5] / 100.;
        }
        P = std::min(P, pCap);
        double active = 0;
        if (multi) active = 5 * 0.015 * (tmPower ? P + *tmPower * 4.0 : 5 * P);
        // 与引擎一致的饱和转换（单调，保持上界成立）
        return saturatingInt(rate * P * 4 + active);
    }

    int eventPoint(int score, double bonus) const {
        double mr = musicRate / 100., dr = bonus / 100. + 1;
        if (!multi) return saturatingInt((100 + int(score / 20000)) * mr * dr);
        long long other = 4LL * score;
        int tm = int(std::min<long long>(other, ceiling) / 340000.);
        double baseScore = 110 + int(score / 17000.) + tm;
        if (cheerful) return saturatingInt(saturatingInt(baseScore * mr * dr) * lifeRate);
        return saturatingInt(baseScore * mr * dr);
    }

    // 目标值的单调"盒"上界
    double value(double P, double M, double sumS, const double* sk5, double B) const {
        P = std::min(P, pCap);
        if (target == RecommendTarget::Mysekai) {
            double pb = std::floor((1 + P / 450000.0) * 10 + 1e-6) / 10.0;
            double eb = std::floor(B + 1e-6) / 100.0;
            return pb * (1 + eb) * 500;
        }
        int ls = liveScore(P, M, sumS, sk5);
        int sc = hasEventPoint ? eventPoint(ls, B) : ls;
        switch (target) {
            case RecommendTarget::Power: return P + double(sc) / SCORE_MAX;
            case RecommendTarget::Skill: return (0.8 * M + 0.2 * sumS) + double(ls) / (SCORE_MAX * 1000.0);
            case RecommendTarget::Bonus: return B + double(sc) / SCORE_MAX;
            default: return sc + double(ls) / SCORE_MAX;
        }
    }

    // ---- 割界用的连续乘积模型（Score 与 Mysekai 目标）
    bool hasCut() const { return target == RecommendTarget::Score || target == RecommendTarget::Mysekai; }
    double Rof(double M, double sumS) const { return rho0 + rhoM * M + rhoS * sumS; }
    // 最高技能超出队长技能的部分对 R 的贡献。队长自由或多人时为 0
    double extraR(double M, double X) const { return rhoX * std::max(0.0, X - M); }
    // (A, C) 对，满足 value <= scale*(A + C*score)*E, score <= P*R + cAdd
    int forms(double A[2], double C[2], double& scale) const {
        if (!hasEventPoint) {  // 挑战live：value = score*(1+1e-7)
            A[0] = 0;
            C[0] = 1 + 1e-7;
            scale = 1;
            return 1;
        }
        scale = musicRate / 100. * lifeRate;
        if (!multi) {
            A[0] = 100;
            C[0] = 1 / 20000.;
            return 1;
        }
        A[0] = 110;
        C[0] = 1 / 17000. + 4 / 340000.;
        A[1] = 110 + ceiling / 340000.;
        C[1] = 1 / 17000.;
        return 2;
    }
    // 连续模型在某点的梯度权重 (wP, wS, wB)
    void gradient(double P, double M, double sumS, double B, double& wP, double& wS, double& wB) const {
        bool capped = P >= pCap;
        P = std::min(P, pCap);
        if (target == RecommendTarget::Mysekai) {
            wP = (1 + B / 100.) / 450000.;
            wB = (1 + P / 450000.) / 100.;
            wS = 0;
            return;
        }
        double A[2], C[2], scale;
        int nf = forms(A, C, scale);
        double R = Rof(M, sumS), E = hasEventPoint ? 1 + B / 100. : 1.0;
        int f = 0;
        if (nf == 2 && 4 * (P * R + cAdd) >= ceiling) f = 1;
        wP = capped ? 0.0 : C[f] * R * E;
        wS = C[f] * P * E * rhoS;
        wB = hasEventPoint ? (A[f] + C[f] * (P * R + cAdd)) / 100. : 0.0;
    }
    // max of (A' + C*min(k t^2, Qbox)) * min(Eub, (T-t)/c) over t in [0, thi]
    static double prodCut3(double Ap, double C, double kappa, double Qbox, double Eub, double c, double T, double thi) {
        thi = std::min(thi, T);
        if (thi < 0) thi = 0;
        auto h = [&](double t) {
            t = std::min(std::max(t, 0.0), thi);
            double Q = std::min(kappa * t * t, Qbox);
            double E = c > 0 ? std::min(Eub, (T - t) / c) : Eub;
            if (E < 0) E = 0;
            return (Ap + C * Q) * E;
        };
        double best = std::max(h(thi), h(0));
        if (c > 0) best = std::max(best, h(T - c * Eub));
        if (kappa > 0) best = std::max(best, h(std::sqrt(Qbox / kappa)));
        if (c > 0 && kappa > 0 && C > 0) {
            double disc = T * T - 3 * Ap / (C * kappa);
            if (disc >= 0) best = std::max(best, h((T + std::sqrt(disc)) / 3));
        }
        return best;
    }
    // 已知 w·x <= W（x = (P, sumS, B) 含常数项的总量）与盒 (Pub, M, Sub, Bub) 时目标值的上界。
    // X 是全队最高技能的上界，只在它高于队长技能 M 时起作用
    double cut(double W, double wP, double wS, double wB, double Pub, double M, double X, double Sub, double Bub, double liveScoreBox) const {
        Pub = std::min(Pub, pCap);
        if (target == RecommendTarget::Mysekai) {
            // value <= 500 * P' * E', P' = 1 + P/450000 + 1e-7, E' = 1 + (B+1e-6)/100
            double a = wP * 450000., c = wB * 100.;
            double Pp = 1 + Pub / 450000. + 1e-7, Ep = 1 + (Bub + 1e-6) / 100.;
            double T = W + a * (1 + 1e-7) + c * (1 + 1e-8);
            auto h = [&](double t) {
                t = std::min(std::max(t, 0.0), T);
                double u = a > 0 ? std::min(Pp, t / a) : Pp;
                double v = c > 0 ? std::min(Ep, (T - t) / c) : Ep;
                return std::max(u, 0.0) * std::max(v, 0.0);
            };
            double best = std::max({h(T / 2), h(a * Pp), h(T - c * Ep)});
            return 500 * best * (1 + 1e-12);
        }
        double A[2], C[2], scale;
        int nf = forms(A, C, scale);
        double extra = extraR(M, X);
        double Rub = Rof(M, Sub) + extra;
        double Eub = hasEventPoint ? 1 + Bub / 100. : 1.0;
        double a = wP, b = rhoS > 0 ? wS / rhoS : 0, c = hasEventPoint ? 100 * wB : 0;
        double T = W + b * (rho0 + rhoM * M + extra) + c;
        double Qbox = Pub * Rub;
        double kappa = (a > 0 && b > 0) ? 1 / (4 * a * b) : 0;  // 0 => 只用 Qbox
        double thi = a * Pub + b * Rub;
        double best = 1e300;
        for (int f = 0; f < nf; ++f) {
            double Ap = A[f] + C[f] * cAdd;
            double v;
            if (kappa > 0)
                v = prodCut3(Ap, C[f], kappa, Qbox, Eub, c, T, thi);
            else if (b > 0) {
                // wP == 0：在 b*R + c*E <= T, R <= Rub, E <= Eub 下最大化 (Ap + C*Pub*R) * E
                double beta = C[f] * Pub / b;
                auto h = [&](double t) {
                    t = std::min(std::max(t, 0.0), std::max(T, 0.0));
                    double Rv = std::min(t / b, Rub);
                    double Ev = c > 0 ? std::min(Eub, (T - t) / c) : Eub;
                    return (Ap + C[f] * Pub * Rv) * std::max(Ev, 0.0);
                };
                v = std::max({h(b * Rub), h(0), h(T)});
                if (c > 0) v = std::max(v, h(T - c * Eub));
                if (c > 0 && beta > 0) v = std::max(v, h((T - Ap / beta) / 2));
            } else
                v = (Ap + C[f] * Qbox) * (c > 0 ? std::min(Eub, T / c) : Eub);
            best = std::min(best, scale * v);
        }
        if (hasEventPoint) best += liveScoreBox / SCORE_MAX;  // + liveScore/1e7 的次键
        return best * (1 + 1e-12) + 1e-9;
    }
};

// 按角色（组）去重的 top-5
struct XbbTop5 {
    double v[5]{};
    int g[5]{};
    int cnt = 0;
    void add(int grp, double val, std::vector<double>& gmax) {
        if (val <= gmax[grp]) return;
        gmax[grp] = val;
        int pos = -1;
        for (int i = 0; i < cnt; ++i)
            if (g[i] == grp) pos = i;
        if (pos < 0) {
            if (cnt < 5)
                pos = cnt++;
            else if (val > v[4])
                pos = 4;
            else
                return;
            g[pos] = grp;
        }
        v[pos] = val;
        while (pos > 0 && v[pos - 1] < v[pos]) {
            std::swap(v[pos - 1], v[pos]);
            std::swap(g[pos - 1], g[pos]);
            --pos;
        }
    }
    void cum(std::array<double, 6>& out) const {
        out[0] = 0;
        for (int i = 1; i <= 5; ++i) out[i] = i <= cnt ? out[i - 1] + v[i - 1] : -1e300;
    }
    double sum(int r) const {
        double total = 0;
        for (int i = 0; i < r; ++i) total += v[i];
        return total;
    }
    // 已选 k 人最多占用前五中的 k 个组，剩余至少能覆盖 5-k 个空位。
    double sumExcluding(uint64_t mask, int r) const {
        double sum = 0;
        for (int i = 0; i < cnt; ++i) {
            if ((mask >> g[i]) & 1) continue;
            sum += v[i];
            if (--r == 0) return sum;
        }
        return -1e300;
    }
};

// 在已选卡之外，剩余槽位各指标独立的乐观上界。
struct XbbRemainder {
    double p = 0, s = 0, b = 0, w = 0, w2 = 0;
    std::array<double, 5> skills{};
};

struct RequiredSlot {
    int character;
    std::vector<int> candidates;
    XbbRemainder after;
};

struct XbbCtx {
    int attr = 0, unit = 0;  // 0 = 混合
    int n = 0;
    // 终章逐队长的上下文只存自己的加成，成员/分组/综合力/技能在 finalizeCtx 前都引用与队长无关的基础上下文
    const XbbCtx* base = nullptr;
    // 基础上下文缓存的与队长无关的根统计量
    double topP = 0, topS = 0, maxS = 0;
    std::vector<double> leaderMax;
    std::array<double, 5> rootSsv{};
    std::vector<const CardDetail*> cd;
    std::vector<int> ci;   // 在 cards 中的下标
    std::vector<int> grp;
    uint64_t charMask = 0;  // 上下文内出现的角色
    std::vector<double> p, s, b, w;
    std::vector<std::array<double, 6>> sp, ss, sb, sw, sw2;  // 后缀按组去重的 top-r 累加和
    std::vector<std::array<double, 5>> ssv;                  // 后缀 top-5 技能值（单人槽位分配用）
    std::vector<XbbTop5> bonusTop;                           // 加成目标按已选角色收紧
    // 同团人数技能卡：叶子处按实际人数收紧
    std::vector<char> special;
    std::vector<double> sOther;
    bool hasSpecial = false;
    double constB = 0;
    double topB = 0;
    double wP = 0, wS = 0, wB = 0;
    double w2P = 0, w2S = 0, w2B = 0;  // Bonus / Power 目标的次键割权重（纯分数梯度）
    double rootUB = -1e300;
    bool refined = false;
};

struct XbbNode {
    double p = 0, s = 0, b = 0, w = 0, m = 0;
    double sk[5] = {0, 0, 0, 0, 0};
    int k = 0;
    uint32_t attrMask = 0, cuMask = 0;  // 已选的属性 / 角色所属组合（WL加成用）
    uint8_t ucnt[16] = {};              // 每个组合的已选人数
    int sel[5] = {0, 0, 0, 0, 0};
};

class XbbSearch {
public:
    XbbSearch(const BaseDeckRecommend& base, DeckCalculator& deckCalc, const MasterData& masterData, int liveType,
              const DeckRecommendConfig& cfg, const std::vector<CardDetail>& cards,
              std::map<int, std::vector<SupportDeckCard>>& supportCards, const std::function<Score(const DeckDetail&)>& sf,
              RecommendCalcInfo& info, int honorBonus, const EventConfig& eventConfig, const MusicMeta& musicMeta,
              const std::vector<CardDetail>& fixedCards)
        : base(base), deckCalc(deckCalc), masterData(masterData), liveType(liveType), cfg(cfg), cards(cards),
          supportCards(supportCards), sf(sf), info(info), honorBonus(honorBonus), eventConfig(eventConfig),
          fixedCards(fixedCards) {
        model.init(musicMeta, liveType, cfg, masterData, eventConfig, int(cards.size()));
        skillMatters = model.target != RecommendTarget::Mysekai;
        scoreModel = model;
        scoreModel.target = RecommendTarget::Score;
        K = cfg.limit;
        member = model.member;
        challenge = model.challenge;
        finale = eventConfig.isWorldBloomFinale;
        requiredChars = resolveRemainingFixedCharacters(cfg, fixedCards, finale);
        // 队长：终章优先取 forcedLeaderCharacterId；否则固定角色首位为队长（终章也是如此，
        // 与 DFS/GA 把固定角色排在卡组最前的结果一致）。两者都没有的终章才枚举队长
        if (finale && cfg.forcedLeaderCharacterId)
            leaderChar = cfg.forcedLeaderCharacterId;
        else if (!cfg.fixedCharacters.empty())
            leaderChar = cfg.fixedCharacters.front();
        // 终章未指定队长时，引擎取输入首卡的角色作为队长，叶子评估要把队长排到最前
        leaderFirst = finale && !cfg.forcedLeaderCharacterId;
        autoLeader = cfg.bestSkillAsLeader && cfg.fixedCharacters.empty() && !finale;
        fixedLeader = leaderChar.has_value();
        for (auto& c : cards) maxCardId = std::max(maxCardId, c.cardId);
        for (auto& [ch, list] : supportCards)
            for (auto& sc : list) maxCardId = std::max(maxCardId, sc.cardId);
        // Mysekai 目标值总是 0.5 的整数倍
        if (model.target == RecommendTarget::Mysekai) quantum = 0.5;
    }

    void run() {
        if (member <= 0 || int(cards.size()) == 0) return;
        if (finale && !leaderChar) {
            // 未指定队长的终章：队长角色由输入首卡决定，队长专属加成和支援列表都依赖它。
            // 枚举队长角色（<=26个子问题，共享一个Top-K），每个子问题都是固定队长的普通搜索
            fixedLeader = true;
            freeFinaleLeader = true;
            auto baseRequired = requiredChars;
            std::vector<int> chars;
            for (auto& c : cards)
                if (std::find(chars.begin(), chars.end(), c.characterId) == chars.end()) chars.push_back(c.characterId);
            struct LeaderState {
                int ch;
                double ub;
                std::vector<XbbCtx> ctxs;
                SupportState sup;
            };
            std::vector<LeaderState> leaders;
            leaders.reserve(chars.size());
            auto setLeader = [&](int ch) {
                leaderChar = ch;
                requiredChars = {ch};
                for (int r : baseRequired)
                    if (r != ch) requiredChars.push_back(r);
            };
            for (int ch : chars) {
                setLeader(ch);
                resetContextState();
                buildContexts();
                double ub = -1e300;
                for (auto& c : ctxs) {
                    c.rootUB = rootBox(c);
                    ub = std::max(ub, c.rootUB);
                }
                leaders.push_back({ch, ub, std::move(ctxs), std::move(sup)});
            }
            // 割界只会降低盒界。反复收紧当前第一名，直到其排名确定。
            // max_element 在同分时取首次出现者，与原来逐队长稳定排序一致。
            auto byBound = [](const XbbCtx& a, const XbbCtx& b) { return a.rootUB < b.rootUB; };
            while (!stopped && !leaders.empty()) {
                auto& leader = *std::max_element(leaders.begin(), leaders.end(),
                    [](const LeaderState& a, const LeaderState& b) { return a.ub < b.ub; });
                if (leader.ub <= -1e299 || pruned(leader.ub)) break;
                setLeader(leader.ch);
                auto& best = *std::max_element(leader.ctxs.begin(), leader.ctxs.end(), byBound);
                if (!best.refined) {
                    prepareCtx(best);
                    leader.ub = std::max_element(leader.ctxs.begin(), leader.ctxs.end(), byBound)->rootUB;
                    continue;
                }
                ctxs = std::move(leader.ctxs);
                sup = std::move(leader.sup);
                leader.ub = -1e300;
                for (auto& c : ctxs)
                    if (!c.refined && !pruned(c.rootUB)) prepareCtx(c);
                searchContexts();
            }
            return;
        }
        buildContexts();
        for (auto& c : ctxs) prepareCtx(c);
        searchContexts();
    }

private:
    const BaseDeckRecommend& base;
    DeckCalculator& deckCalc;
    const MasterData& masterData;
    int liveType;
    const DeckRecommendConfig& cfg;
    const std::vector<CardDetail>& cards;
    std::map<int, std::vector<SupportDeckCard>>& supportCards;
    const std::function<Score(const DeckDetail&)>& sf;
    RecommendCalcInfo& info;
    int honorBonus;
    const EventConfig& eventConfig;
    const std::vector<CardDetail>& fixedCards;

    XbbModel model, scoreModel;
    bool skillMatters = true;  // Mysekai 目标与技能无关
    int K = 1, member = 5;
    bool challenge = false, finale = false, autoLeader = false, fixedLeader = false, freeFinaleLeader = false;
    bool leaderFirst = false;
    std::optional<int> leaderChar;
    std::vector<int> requiredChars;
    std::unordered_set<uint64_t> seen;
    double quantum = 0;
    bool stopped = false;
    const int piapro = Enums::Unit::piapro;

    std::vector<XbbCtx> ctxs;
    std::vector<double> bonusTab;
    int maxCardId = 0;
    std::vector<const CardDetail*> cur;

    // 支援卡组：可分离上界 T - sum_i max(0, sigma_i - v_{N+1})，叶子处精确计算。按卡牌ID直接下标
    struct SupportState {
        const std::vector<SupportDeckCard>* list = nullptr;
        std::vector<double> prefix;
        std::vector<int> pos;         // 卡牌ID -> 在支援列表中的位置，-1 为不在列表
        std::vector<double> penalty;  // 卡牌ID -> 可分离罚项
        int N = 0;
        double top = 0;
    };
    SupportState sup;
    // WL 异属性加成 / 终章组合混编加成
    double dAttr[6] = {0, 0, 0, 0, 0, 0}, shuf[6] = {0, 0, 0, 0, 0, 0};
    bool hasExtra = false;

    double threshold() const {
        if (int(info.deckQueue.size()) < K) return -1e300;
        return info.deckQueue.top().targetValue;
    }
    bool pruned(double ub) const {
        double thr = threshold();
        if (quantum > 0) return ub < thr + quantum - 1e-6;
        return ub <= thr;
    }
    // 新增的剪枝保留临界同分项，避免改变原遍历顺序下的堆更新和同分取舍。
    bool strictlyWorse(double ub) const {
        return ub + std::abs(ub) * 1e-12 + 1e-9 < threshold();
    }

    // ---- 每张卡在某个上下文里的乐观值
    // 规范上下文为 (ctxUnit, attrSame) 的所有卡组里该卡综合力的上界。
    // ctxHasVS：上下文卡池含VS卡；ctxHasSupport：含有附属组合的卡
    int powerUB(const CardDetail& c, int ctxUnit, bool attrSame, bool ctxHasVS, bool ctxHasSupport) const {
        auto normal = [&](bool unitSame, bool piaproSame) {
            int bestv = 0;
            for (int unit : c.units) {
                bool same = unit == piapro ? piaproSame : unitSame;
                bestv = std::max(bestv, c.power.get(unit, same ? 5 : 1, attrSame ? 5 : 1).total);
            }
            return bestv;
        };
        bool table = !c.multiUnitPower.empty() && cfg.multiUnitBonusEvaluation != MultiUnitBonusEvaluation::ForceOff;
        bool forceOn = cfg.multiUnitBonusEvaluation == MultiUnitBonusEvaluation::ForceOn;
        auto tab = [&](bool chAll, bool supAll) { return c.multiUnitPower[multiUnitPowerIndex(chAll, supAll, attrSame)].total; };
        bool isVS = getCardCharacterUnit(c) == piapro;
        bool hasSupport = getCardSupportUnit(c) != Enums::Unit::none;
        if (member < 5 || ctxUnit == 0) {
            // 没有组合凑满5人。member==5时这样的卡组一定是多组合编成；member<5时两种都可能
            int v = -1;
            if (table) v = tab(false, false);
            if (!table || (member < 5 && !forceOn)) v = std::max(v, normal(false, false));
            return v;
        }
        if (ctxUnit != piapro) {
            if (!isVS) {
                int v = -1;
                if (!table || !forceOn) v = normal(true, false);                        // 纯同团（非多组合）
                if (table && (ctxHasVS || forceOn)) v = std::max(v, tab(true, false));  // 有VS成员即为多组合
                return v;
            }
            // 附属组合为 ctxUnit 的VS卡：卡组是多组合编成；全VS的子情况一并松弛
            if (table) return std::max(tab(false, true), tab(true, true));
            return normal(true, true);
        }
        // piapro 上下文：全VS，无共同附属组合
        int v = -1;
        if (table && (hasSupport || ctxHasSupport || forceOn)) v = tab(true, false);
        if (!table || (!hasSupport && !forceOn)) v = std::max(v, normal(false, true));
        return v;
    }

    void unitRange(int ctxUnit, int unit, int& lo, int& hi) const {
        lo = 1, hi = std::min(member, 5);
        if (member == 5) {
            if (ctxUnit != 0 && unit == ctxUnit)
                lo = hi = 5;
            else if (ctxUnit != 0 && unit == piapro)
                hi = 5;  // 松弛：全VS子情况
            else
                hi = 4;
        }
    }

    // 技能上界，与 DeckCalculator::forEachDeckDetail 的状态选择对应：
    // s2 = 组合人数状态（含同技能吸分/异组的提升），s1 = 另一个技能（吸分/异组）；
    // 吸分实际值 = 基础 + min(...) <= 基础 + 吸分上限。
    // keepAfterTrainingState 时不枚举，默认立绘非花后且 s2 为花后技能时改用 s1。
    double skillUB(const CardDetail& c, int ctxUnit) const {
        auto ref = c.skill.get(Enums::Unit::ref, 1, 1);
        double refFull = ref.scoreUp + ref.scoreUpReferenceMax;
        DeckCardSkillDetail diffs[3];
        for (int k = 0; k <= 2; ++k) diffs[k] = c.skill.get(Enums::Unit::diff, k, 1);
        bool keep = cfg.keepAfterTrainingState;
        bool forcedBefore = c.defaultImage != Enums::DefaultImage::special_training;
        double bestv = 0;
        for (int unit : c.units) {
            int lo, hi;
            unitRange(ctxUnit, unit, lo, hi);
            for (int k = lo; k <= hi; ++k) {
                auto e = c.skill.get(unit, k, 1);
                double v;
                if (!keep) {
                    v = std::max(e.scoreUp, refFull);
                    for (auto& d : diffs) v = std::max(v, d.scoreUp);
                } else if (forcedBefore && e.isAfterTraining) {
                    v = 0;
                    if (ref.skillId != e.skillId) v = std::max(v, refFull);
                    for (auto& d : diffs)
                        if (d.skillId != e.skillId) v = std::max(v, d.scoreUp);
                } else {
                    v = e.scoreUp;
                    if (ref.skillId == e.skillId && ref.hasScoreUpReference) v = std::max(v, refFull);
                    for (auto& d : diffs)
                        if (d.skillId == e.skillId) v = std::max(v, d.scoreUp);
                }
                bestv = std::max(bestv, v);
            }
        }
        return bestv;
    }

    void canonical(const std::vector<const CardDetail*>& deck, int& a, int& u) const {
        a = 0;
        u = 0;
        if (int(deck.size()) < 5) return;
        int am[16] = {}, um[16] = {};
        for (auto* c : deck) {
            am[c->attr]++;
            for (int x : c->units) um[x]++;
        }
        if (am[deck[0]->attr] == 5) a = deck[0]->attr;
        for (int x = 0; x < 16; ++x)
            if (um[x] == 5 && x != piapro) u = x;
        if (u == 0 && um[piapro] == 5) u = piapro;
    }

    void resetContextState() {
        ctxs.clear();
        sup = SupportState{};
    }

    void buildContexts() {
        int evType = eventConfig.eventType, evId = eventConfig.eventId;
        bool wl = evType == Enums::EventType::world_bloom;
        double supportTop = 0;
        if (!supportCards.empty()) {
            int N = deckCalc.getWorldBloomSupportDeckCount(evId);
            const std::vector<SupportDeckCard>* list = nullptr;
            if (finale) {
                if (leaderChar) {
                    auto it = supportCards.find(*leaderChar);
                    if (it != supportCards.end()) list = &it->second;
                }
            } else
                list = &supportCards.begin()->second;
            if (list) {
                double vNext = int(list->size()) > N ? (*list)[N].bonus : 0.0;
                sup.list = list;
                sup.N = N;
                sup.prefix.assign(list->size() + 1, 0.0);
                sup.pos.assign(maxCardId + 1, -1);
                sup.penalty.assign(maxCardId + 1, 0.0);
                for (int i = 0; i < int(list->size()); ++i) {
                    int id = (*list)[i].cardId;
                    if (i < N) supportTop += (*list)[i].bonus;
                    sup.prefix[i + 1] = sup.prefix[i] + (*list)[i].bonus;
                    if (id < 0 || id > maxCardId) continue;
                    sup.penalty[id] = std::max(0.0, (*list)[i].bonus - vNext);
                    sup.pos[id] = i;
                }
            } else {
                for (auto& [ch, l] : supportCards) {
                    double t = 0;
                    for (int i = 0; i < int(l.size()) && i < N; ++i) t += l[i].bonus;
                    supportTop = std::max(supportTop, t);
                }
            }
        }
        if (wl) {
            hasExtra = true;
            for (auto& it : masterData.worldBloomDifferentAttributeBonuses)
                if (it.attributeCount >= 0 && it.attributeCount <= 5) dAttr[it.attributeCount] = it.bonusRate;
            for (int x = 0; x <= 5; ++x) shuf[x] = masterData.getWorldBloomShuffleUnitBonus(evId, x);
        }
        bool anyBonus = true;
        for (auto& c : cards)
            if (!c.maxEventBonus.has_value()) anyBonus = false;
        bonusTab.assign(cards.size(), 0.0);
        for (size_t ci = 0; ci < cards.size(); ++ci) {
            auto& card = cards[ci];
            double bb = anyBonus ? card.maxEventBonus.value() : 0.0;
            if (finale && leaderChar && card.characterId != *leaderChar)
                bb -= card.leaderHonorEventBonus.value_or(0.0) + card.leaderLimitEventBonus.value_or(0.0);
            if (sup.list) bb -= sup.penalty[card.cardId];
            bonusTab[ci] = bb;
        }
        if (!baseBuilt) buildBaseContexts();
        // 只有加成与固定角色约束依赖终章队长；综合力/技能上界在各队长间复用
        for (const auto& baseCtx : baseCtxs) {
            bool ok = true;
            for (int rc : requiredChars) ok &= ((baseCtx.charMask >> rc) & 1) != 0;
            if (!ok) continue;
            XbbCtx c;
            c.base = &baseCtx;
            c.attr = baseCtx.attr;
            c.unit = baseCtx.unit;
            c.n = baseCtx.n;
            c.constB = supportTop;
            c.b.resize(c.n);
            XbbTop5 tb;
            std::vector<double> gb(challenge ? c.n : 32, -1e300);
            for (int i = 0; i < c.n; ++i) {
                c.b[i] = bonusTab[baseCtx.ci[i]];
                tb.add(baseCtx.grp[i], c.b[i], gb);
            }
            c.topB = tb.sum(member);
            ctxs.push_back(std::move(c));
        }
    }

    // 与队长无关的上下文部分：成员、分组、综合力与技能上界，以及与固定卡相关的可行性
    bool baseBuilt = false;
    std::vector<XbbCtx> baseCtxs;
    void buildBaseContexts() {
        baseBuilt = true;
        std::vector<int> attrs{0}, units{0};
        if (member == 5) {
            for (int a : Enums::Attr::specificAttrs) attrs.push_back(a);
            for (int u : Enums::Unit::specificUnits) units.push_back(u);
        }
        // 卡池全部同属性/同组合时，"混合"上下文为空
        bool poolOneAttr = !cards.empty(), poolOneUnitNonPiapro = false, poolAllPiapro = !cards.empty();
        for (auto& c : cards) {
            if (c.attr != cards[0].attr) poolOneAttr = false;
            if (std::find(c.units.begin(), c.units.end(), piapro) == c.units.end()) poolAllPiapro = false;
        }
        int sharedUnit = 0;
        for (int u : Enums::Unit::specificUnits) {
            if (u == piapro) continue;
            bool all = !cards.empty();
            for (auto& c : cards)
                if (std::find(c.units.begin(), c.units.end(), u) == c.units.end()) all = false;
            if (all) sharedUnit = u, poolOneUnitNonPiapro = true;
        }
        std::vector<std::array<double, 3>> skillTab(cards.size(), {-1.0, -1.0, -1.0});
        // 每张卡只分入适用的上下文，保留原卡池顺序。
        std::vector<int> buckets[ATTR_ENUM_MAX][UNIT_MAX];
        for (int i = 0; i < int(cards.size()); ++i) {
            const auto& card = cards[i];
            buckets[0][0].push_back(i);
            if (member != 5) continue;
            buckets[card.attr][0].push_back(i);
            for (int u : card.units) {
                auto& mixed = buckets[0][u];
                if (!mixed.empty() && mixed.back() == i) continue;
                mixed.push_back(i);
                buckets[card.attr][u].push_back(i);
            }
        }
        baseCtxs.reserve(attrs.size() * units.size());
        for (int a : attrs)
            for (int u : units) {
                if (member == 5) {
                    if (a == 0 && poolOneAttr) continue;
                    if (u == 0 && (poolOneUnitNonPiapro || poolAllPiapro)) continue;
                    if (u == piapro && poolOneUnitNonPiapro) continue;
                    if (u != 0 && u != piapro && poolOneUnitNonPiapro && u != sharedUnit) continue;
                }
                const auto& ids = buckets[a][u];
                if (int(ids.size()) < member) continue;
                XbbCtx c;
                c.attr = a;
                c.unit = u;
                bool ctxHasVS = false, ctxHasSupport = false;
                for (int ci : ids) {
                    const auto& card = cards[ci];
                    if (getCardCharacterUnit(card) == piapro) ctxHasVS = true;
                    if (getCardSupportUnit(card) != Enums::Unit::none) ctxHasSupport = true;
                    if (ctxHasVS && ctxHasSupport) break;
                }
                c.cd.reserve(ids.size());
                c.ci.reserve(ids.size());
                c.grp.reserve(ids.size());
                c.p.reserve(ids.size());
                c.s.reserve(ids.size());
                for (int ci : ids) {
                    const auto& card = cards[ci];
                    c.cd.push_back(&card);
                    c.ci.push_back(ci);
                    c.grp.push_back(challenge ? int(c.cd.size()) - 1 : card.characterId);
                    c.charMask |= 1ULL << card.characterId;
                    c.p.push_back(powerUB(card, u, a != 0, ctxHasVS, ctxHasSupport));
                    int kind = u == 0 ? 0 : (u == piapro ? 2 : 1);
                    if (skillTab[ci][kind] < 0) skillTab[ci][kind] = skillUB(card, u);
                    c.s.push_back(skillTab[ci][kind]);
                }
                c.n = int(c.cd.size());
                // 可行性：互异组数足够，包含固定卡（固定角色按队长另行检查）
                if (!challenge && std::popcount(c.charMask) < member) continue;
                bool ok = true;
                for (auto& fc : fixedCards) {
                    bool f = false;
                    for (auto* x : c.cd)
                        if (x->cardId == fc.cardId) f = true;
                    ok &= f;
                }
                if (!ok) continue;
                computeBaseStats(c);
                baseCtxs.push_back(std::move(c));
            }
    }

    void computeBaseStats(XbbCtx& B) const {
        int G = challenge ? B.n : 32;
        if (freeFinaleLeader) B.leaderMax.resize(CHARACTER_ID_MAX + 1);
        XbbTop5 tp, ts;
        std::vector<double> gp(G, -1e300), gs(G, -1e300);
        double sm = 0;
        for (int i = 0; i < B.n; ++i) {
            tp.add(B.grp[i], B.p[i], gp), ts.add(B.grp[i], B.s[i], gs);
            if (freeFinaleLeader) B.leaderMax[B.grp[i]] = std::max(B.leaderMax[B.grp[i]], B.s[i]);
            sm = std::max(sm, B.s[i]);
        }
        B.topP = tp.sum(member);
        B.topS = ts.sum(member);
        for (int k = 0; k < 5; ++k) B.rootSsv[k] = k < ts.cnt ? ts.v[k] : 0.0;
        B.maxS = sm;
    }

    // 终章自由队长的粗界只算盒界，暂不迭代选权重。
    double rootBox(const XbbCtx& c) const {
        const auto& B = *c.base;
        double m = B.leaderMax[leaderChar.value_or(0)];
        auto skills = B.rootSsv;
        if (member < 5) {
            // 与 nodeUB 相同：填充位取队长上界和成员技能上界中的最大者
            double x = m;
            for (int i = 0; i < member; ++i) x = std::max(x, skills[i]);
            std::fill(skills.begin() + member, skills.end(), x);
            std::sort(skills.begin(), skills.end(), std::greater<>());
        }
        double b = c.constB + c.topB + extraUB(c, XbbNode{}, member);
        return model.value(honorBonus + B.topP, m, B.topS, skills.data(), b);
    }

    // 迭代线性化选权重，计算根上界
    void prepareCtx(XbbCtx& c) {
        const XbbCtx& B = *c.base;
        int n = c.n;
        int G = challenge ? n : 32;
        double Pc = B.topP + honorBonus, Sc = B.topS, Bc = c.topB + c.constB;
        double Mc = B.maxS;
        double wP = 0, wS = 0, wB = 0;
        if (model.hasCut()) {
            double x[4] = {Pc, Mc, Sc, Bc};
            for (int it = 0; it < 3; ++it) {
                model.gradient(x[0], x[1], x[2], x[3], wP, wS, wB);
                // 按 w 贪心取 member 个互异组
                std::vector<double> gm(G, -1e300);
                std::vector<int> gi(G, -1);
                for (int i = 0; i < n; ++i) {
                    double w = wP * B.p[i] + wS * B.s[i] + wB * c.b[i];
                    if (w > gm[B.grp[i]]) gm[B.grp[i]] = w, gi[B.grp[i]] = i;
                }
                std::vector<int> ord;
                for (int g = 0; g < G; ++g)
                    if (gi[g] >= 0) ord.push_back(gi[g]);
                std::partial_sort(ord.begin(), ord.begin() + member, ord.end(),
                                  [&](int x1, int y1) { return gm[B.grp[x1]] > gm[B.grp[y1]]; });
                double p = honorBonus, s = 0, b = c.constB, m = 0;
                for (int k = 0; k < member; ++k) p += B.p[ord[k]], s += B.s[ord[k]], b += c.b[ord[k]], m = std::max(m, B.s[ord[k]]);
                x[0] = p, x[1] = m, x[2] = s, x[3] = b;
            }
            model.gradient(x[0], x[1], x[2], x[3], wP, wS, wB);
        } else {
            // 主键 + 分数模型的微小梯度作为次序
            double gP, gS, gB;
            scoreModel.gradient(Pc, Mc, Sc, Bc, gP, gS, gB);
            double norm = gP * Pc + gS * Sc + gB * std::max(Bc, 1.0);
            if (norm <= 0) norm = 1;
            double d = 1e-4 / norm;
            wP = gP * d, wS = gS * d, wB = gB * d;
            c.w2P = gP / norm, c.w2S = gS / norm, c.w2B = gB / norm;
            if (model.target == RecommendTarget::Power) wP += 1;
            if (model.target == RecommendTarget::Skill) wS += 1;
            if (model.target == RecommendTarget::Bonus) wB += 1;
        }
        c.wP = wP, c.wS = wS, c.wB = wB;
        // 根上界：整体按组去重的 top-member 和（此时还不需要排序）
        // 综合力/技能部分与队长无关，取基础上下文的缓存
        XbbTop5 tw, tw2;
        std::vector<double> gw(G, -1e300), gw2(G, -1e300);
        bool lex = !model.hasCut();
        for (int i = 0; i < n; ++i) {
            int g = B.grp[i];
            tw.add(g, wP * B.p[i] + wS * B.s[i] + wB * c.b[i], gw);
            if (lex) tw2.add(g, c.w2P * B.p[i] + c.w2S * B.s[i] + c.w2B * c.b[i], gw2);
        }
        XbbNode root{};
        root.p = honorBonus;
        root.b = c.constB;
        root.w = wP * honorBonus + wB * c.constB;
        if (freeFinaleLeader)
            root.m = B.leaderMax[leaderChar.value_or(0)];
        else if (fixedLeader)
            for (int i = 0; i < n; ++i)
                if (B.cd[i]->characterId == *leaderChar) root.m = std::max(root.m, B.s[i]);
        c.rootUB = nodeUB(c, root, member, {B.topP, B.topS, c.topB, tw.sum(member), lex ? tw2.sum(member) : 0, B.rootSsv});
        c.refined = true;
    }

    // 按 w 排序并建立后缀数组（只对真正搜索的上下文做）
    void finalizeCtx(XbbCtx& c) {
        if (c.base) {
            c.cd = c.base->cd, c.grp = c.base->grp, c.p = c.base->p, c.s = c.base->s;
            c.base = nullptr;
        }
        int n = c.n;
        int G = challenge ? n : 32;
        double wP = c.wP, wS = c.wS, wB = c.wB;
        std::vector<int> idx(n);
        std::vector<double> w(n);
        for (int i = 0; i < n; ++i) idx[i] = i, w[i] = wP * c.p[i] + wS * c.s[i] + wB * c.b[i];
        std::sort(idx.begin(), idx.end(), [&](int x1, int y1) {
            return w[x1] != w[y1] ? w[x1] > w[y1] : c.cd[x1]->cardId < c.cd[y1]->cardId;
        });
        auto perm = [&](auto& v) {
            auto t = v;
            for (int i = 0; i < n; ++i) v[i] = t[idx[i]];
        };
        perm(c.cd), perm(c.grp), perm(c.p), perm(c.s), perm(c.b);
        c.w.resize(n);
        for (int i = 0; i < n; ++i) c.w[i] = w[idx[i]];
        c.sp.assign(n + 1, {}), c.ss.assign(n + 1, {}), c.sb.assign(n + 1, {}), c.sw.assign(n + 1, {}), c.sw2.assign(n + 1, {});
        c.ssv.assign(n + 1, {});
        if (!challenge && model.target == RecommendTarget::Bonus) c.bonusTop.resize(n);
        XbbTop5 tp, ts, tb, tw, tw2;
        std::vector<double> gp(G, -1e300), gs(G, -1e300), gb(G, -1e300), gw(G, -1e300), gw2(G, -1e300);
        tp.cum(c.sp[n]), ts.cum(c.ss[n]), tb.cum(c.sb[n]), tw.cum(c.sw[n]), tw2.cum(c.sw2[n]);
        for (int i = n - 1; i >= 0; --i) {
            int g = c.grp[i];
            tp.add(g, c.p[i], gp), ts.add(g, c.s[i], gs), tb.add(g, c.b[i], gb), tw.add(g, c.w[i], gw);
            tw2.add(g, c.w2P * c.p[i] + c.w2S * c.s[i] + c.w2B * c.b[i], gw2);
            tp.cum(c.sp[i]), ts.cum(c.ss[i]), tb.cum(c.sb[i]), tw.cum(c.sw[i]), tw2.cum(c.sw2[i]);
            for (int k = 0; k < 5; ++k) c.ssv[i][k] = k < ts.cnt ? ts.v[k] : 0.0;
            if (!c.bonusTop.empty()) c.bonusTop[i] = tb;
        }
        buildSpecial(c);
    }

    // 同团人数技能卡在叶子处按实际人数收紧（仅5人卡组；人数计数与引擎一致）
    void buildSpecial(XbbCtx& c) const {
        c.special.assign(c.n, 0), c.sOther.assign(c.n, 0.0);
        c.hasSpecial = false;
        if (member != 5 || !skillMatters) return;
        for (int i = 0; i < c.n; ++i) {
            const CardDetail& cd = *c.cd[i];
            bool sp = false;
            for (int u : cd.units) {
                int lo, hi;
                unitRange(c.unit, u, lo, hi);
                if (lo < hi && cd.skill.get(u, hi, 1).scoreUp != cd.skill.get(u, lo, 1).scoreUp) sp = true;
            }
            if (!sp) continue;
            c.special[i] = 1;
            c.hasSpecial = true;
            auto ref = cd.skill.get(Enums::Unit::ref, 1, 1);
            double o = ref.scoreUp + ref.scoreUpReferenceMax;
            for (int k = 0; k <= 2; ++k) o = std::max(o, cd.skill.get(Enums::Unit::diff, k, 1).scoreUp);
            c.sOther[i] = o;
        }
    }
    // 已知各组合最终人数时，同团人数技能卡的乐观技能
    double leafSkill(const XbbCtx& c, int i, const uint8_t* ucnt) const {
        const CardDetail& cd = *c.cd[i];
        double v = c.sOther[i];
        for (int u : cd.units) {
            int lo, hi;
            unitRange(c.unit, u, lo, hi);
            int top = std::min(hi, int(ucnt[u]));
            if (top < lo) top = lo;
            for (int k = lo; k <= top; ++k) v = std::max(v, cd.skill.get(u, k, 1).scoreUp);
        }
        return std::min(v, c.s[i]);
    }

    // 已选卡 + r 个空位时（异属性加成 + 终章混编加成）的上界
    double extraUB(const XbbCtx& c, const XbbNode& nd, int r) const {
        if (!hasExtra) return 0;
        int ca = std::popcount(nd.attrMask), cu = std::popcount(nd.cuMask);
        int lo = std::max(ca, 1), hi = std::min(ca + r, 5);
        if (member == 5) {
            if (c.attr != 0)
                lo = hi = 1;
            else
                lo = std::max(lo, 2);
        }
        double d = 0, e = 0;
        for (int x = lo; x <= hi; ++x) d = std::max(d, dAttr[x]);
        int lo2 = std::max(cu, 1), hi2 = std::min(cu + r, 5);
        for (int x = lo2; x <= hi2; ++x) e = std::max(e, shuf[x]);
        return d + e;
    }
    void addCard(const XbbCtx& c, XbbNode& nd, int j) const {
        nd.p += c.p[j], nd.s += c.s[j], nd.b += c.b[j], nd.w += c.w[j];
        if (fixedLeader) {
            if (c.cd[j]->characterId == *leaderChar) nd.m = c.s[j];
        } else
            nd.m = std::max(nd.m, c.s[j]);
        nd.sel[nd.k] = j;
        for (int u : c.cd[j]->units) nd.ucnt[u]++;
        nd.sk[nd.k++] = c.s[j];
        nd.attrMask |= 1u << c.cd[j]->attr;
        nd.cuMask |= 1u << getCardCharacterUnit(*c.cd[j]);
    }

    double nodeUB(const XbbCtx& c, const XbbNode& nd, int r, const XbbRemainder& rem) const {
        double xb = extraUB(c, nd, r);
        double Pub = nd.p + rem.p, Sub = nd.s + rem.s, Bub = nd.b + rem.b + xb;
        double M = fixedLeader ? nd.m : std::max(nd.m, rem.skills[0]);
        if (model.lowerBoundScoreUp > 0 && 0.8 * M + 0.2 * Sub < model.lowerBoundScoreUp) return -1e300;
        double sk5[5];
        double X = M;  // 全队最高技能的上界；队长固定时可能高于 M
        if (!model.multi) {
            int q = 0;
            for (int i = 0; i < nd.k; ++i) sk5[q++] = nd.sk[i];
            for (int i = 0; i < r; ++i) sk5[q++] = rem.skills[i];
            for (int i = 0; i < q; ++i) X = std::max(X, sk5[i]);
            while (q < 5) sk5[q++] = X;  // 填充位按最高技能估计：平均顺序下它必须不低于成员均值
            std::sort(sk5, sk5 + 5, std::greater<>());
        }
        double box = model.value(Pub, M, Sub, sk5, Bub);
        if (pruned(box)) return box;
        if (!model.hasCut()) {
            // Bonus / Power：value = 主键 + sc/SCORE_MAX。主键用盒界，sc 用第二个有效不等式 w2·x <= W2 下的分数割界
            if (model.target != RecommendTarget::Bonus && model.target != RecommendTarget::Power) return box;
            double ls2 = scoreModel.liveScore(Pub, M, Sub, sk5);
            double W2 = c.w2P * nd.p + c.w2S * nd.s + c.w2B * nd.b + rem.w2 + c.w2B * xb;
            double sc = scoreModel.cut(W2, c.w2P, c.w2S, c.w2B, Pub, M, X, Sub, Bub, ls2);
            double prim = model.target == RecommendTarget::Bonus ? Bub : std::min(Pub, model.pCap);
            return std::min(box, (prim + sc / SCORE_MAX) * (1 + 1e-12) + 1e-9);
        }
        double ls = model.target == RecommendTarget::Mysekai ? 0 : model.liveScore(Pub, M, Sub, sk5);
        double cut = model.cut(nd.w + rem.w + c.wB * xb, c.wP, c.wS, c.wB, Pub, M, X, Sub, Bub, ls);
        return std::min(box, cut);
    }

    bool pruneSuffix(const XbbCtx& c, const XbbNode& nd, int j, int r, uint64_t mask) const {
        if (c.sp[j][r] < -1e299) return true;
        XbbRemainder rem{c.sp[j][r], c.ss[j][r], c.sb[j][r], c.sw[j][r], c.sw2[j][r], c.ssv[j]};
        if (mask && !c.bonusTop.empty()) {
            rem.b = c.bonusTop[j].sumExcluding(mask, r);
            if (rem.b < -1e299) return true;
        }
        double ub = nodeUB(c, nd, r, rem);
        if (!pruned(ub)) return false;
        if (rem.b == c.sb[j][r] || strictlyWorse(ub)) return true;
        rem.b = c.sb[j][r];
        return pruned(nodeUB(c, nd, r, rem));
    }

    // ---- 叶子：交给引擎精确评估
    void offer(const std::vector<const CardDetail*>& deckIn) {
        std::array<int, 5> ids{};
        int n = int(deckIn.size());
        for (int i = 0; i < n; ++i) ids[i] = deckIn[i]->cardId;
        std::sort(ids.begin(), ids.begin() + n);
        uint64_t h = 1469598103934665603ULL;
        for (int i = 0; i < n; ++i) h = (h ^ uint64_t(ids[i])) * 1099511628211ULL;
        if (freeFinaleLeader) h = (h ^ uint64_t(1000003 + *leaderChar)) * 1099511628211ULL;
        if (!seen.insert(h).second) return;
        // 规范输入顺序：期间限定加成大的在前（上限会丢弃靠后的卡），再按卡牌ID
        auto deck = deckIn;
        std::stable_sort(deck.begin(), deck.end(), [](const CardDetail* x, const CardDetail* y) {
            double lx = x->limitedEventBonus.value_or(0.0), ly = y->limitedEventBonus.value_or(0.0);
            return lx != ly ? lx > ly : x->cardId < y->cardId;
        });
        if (leaderFirst && leaderChar) {  // 引擎取输入首卡的角色作为终章队长
            auto it = std::find_if(deck.begin(), deck.end(), [&](const CardDetail* x) { return x->characterId == *leaderChar; });
            if (it != deck.end() && it != deck.begin()) std::rotate(deck.begin(), it, it + 1);
        }
        bool padOrder = fixedCards.empty() && autoLeader && member < 5;           // 不足5人时用输入首卡填充
        bool leaderOrder = fixedCards.empty() && !autoLeader && !leaderChar;       // 输入首卡即队长
        int rounds = (padOrder || leaderOrder) ? n : 1;
        for (int f = 0; f < rounds; ++f) {
            auto d = deck;
            if (f) std::rotate(d.begin(), d.begin() + f, d.begin() + f + 1);
            auto ret = base.getBestPermutation(deckCalc, d, supportCards, sf, honorBonus, eventConfig.eventType,
                                               eventConfig.eventId, liveType, cfg);
            if (ret.bestDeck) info.update(*ret.bestDeck, K);
        }
    }

    // 精确支援卡组加成（主卡组成员不能当支援）+ 精确的异属性/混编项
    double leafBonusTight(const XbbCtx& c, const XbbNode& nd) const {
        int pos[5];
        double b = 0;
        int n = int(cur.size());
        for (int i = 0; i < n; ++i) {
            int id = cur[i]->cardId;
            int p = (id >= 0 && id <= maxCardId) ? sup.pos[id] : -1;
            pos[i] = p < 0 ? 1 << 30 : p;
            if (p >= 0) b += sup.penalty[id];  // 撤销可分离的罚项
        }
        std::sort(pos, pos + n);
        int limit = sup.N;
        double removed = 0;
        for (int i = 0; i < n; ++i)
            if (pos[i] < limit) {
                removed += (*sup.list)[pos[i]].bonus;
                limit++;
            }
        limit = std::min(limit, int(sup.list->size()));
        double support = sup.prefix[limit] - removed;
        // nd.b = sum(raw - penalty) + supportTop  =>  raw sum = nd.b - supportTop + sum(penalty)
        return nd.b - sup.prefix[std::min(sup.N, int(sup.list->size()))] + b + support + extraUB(c, nd, 0);
    }

    // 完整卡组的代理值（实效下限无法满足时为 -1e300）
    double leafSurrogate(const XbbCtx& c, const XbbNode& nd) const {
        double leafM = nd.m, leafS = nd.s;
        double vals[5];
        int nv = 0;
        if (c.hasSpecial) {
            double sSel = 0, mSel = 0;
            bool leaderSeen = false;
            for (int t = 0; t < nd.k; ++t) {
                int i = nd.sel[t];
                double v = c.special[i] ? leafSkill(c, i, nd.ucnt) : c.s[i];
                sSel += v;
                vals[nv++] = v;
                if (fixedLeader) {
                    if (c.cd[i]->characterId == *leaderChar) mSel = v, leaderSeen = true;
                } else
                    mSel = std::max(mSel, v);
            }
            leafS = std::min(leafS, sSel);
            leafM = std::min(leafM, fixedLeader ? (leaderSeen ? mSel : nd.m) : mSel);
        } else {
            for (int t = 0; t < nd.k; ++t) vals[nv++] = nd.sk[t];
        }
        double sk5[5];
        if (!model.multi) {
            int q = 0;
            double X = leafM;
            for (int i = 0; i < nv; ++i) X = std::max(X, sk5[q++] = vals[i]);
            while (q < 5) sk5[q++] = X;
            std::sort(sk5, sk5 + 5, std::greater<>());
        }
        if (model.lowerBoundScoreUp > 0 && 0.8 * leafM + 0.2 * leafS < model.lowerBoundScoreUp) return -1e300;
        double bLeaf = nd.b + extraUB(c, nd, 0);
        if (sup.list) bLeaf = std::min(bLeaf, leafBonusTight(c, nd));
        return model.value(nd.p, leafM, leafS, sk5, bLeaf) * (1 + 1e-12) + 1e-9;
    }

    void dfs(const XbbCtx& c, XbbNode& nd, int start, uint64_t mask, std::vector<char>& used) {
        int r = member - nd.k;
        if (r == 0) {
            double v = leafSurrogate(c, nd);
            if (v < -1e299 || pruned(v)) return;
            int a, u;
            canonical(cur, a, u);
            if (a != c.attr || u != c.unit) return;  // 由它的规范上下文负责
            offer(cur);
            return;
        }
        // WL3 多人综合力：第 K 名已经封顶时，最后一张卡只可能靠次键胜出。
        // 按原顺序筛掉严格落后的单卡，临界同分仍走原有后缀剪枝和精算。
        bool capped = r == 1 && model.multi && model.target == RecommendTarget::Power
            && model.pCap == worldBloom3TotalPowerLimit && int(info.deckQueue.size()) >= K
            && info.deckQueue.top().power.total == model.pCap;
        for (int j = start; j < c.n; ++j) {
            if (info.isTimeout()) {
                stopped = true;
                return;
            }
            if (capped && nd.p + c.p[j] >= model.pCap) {
                if ((mask >> c.grp[j]) & 1) continue;
                XbbNode last = nd;
                addCard(c, last, j);
                double bonus = last.b + extraUB(c, last, 0);
                if (strictlyWorse(model.value(model.pCap, last.m, last.s, nullptr, bonus))) continue;
            }
            if (pruneSuffix(c, nd, j, r, mask)) break;  // 后缀缩短时，可用角色的上界单调不增
            int g = c.grp[j];
            if (challenge ? used[g] : ((mask >> g) & 1)) continue;
            XbbNode ch = nd;
            addCard(c, ch, j);
            uint64_t nextMask = challenge ? 0 : (mask | (1ULL << g));
            if (r > 1 && pruneSuffix(c, ch, j + 1, r - 1, nextMask)) continue;
            cur.push_back(c.cd[j]);
            if (challenge) used[g] = 1;
            dfs(c, ch, j + 1, nextMask, used);
            if (challenge) used[g] = 0;
            cur.pop_back();
            if (stopped) return;
        }
    }

    // 为每个必选角色预计算选完它之后的上界。各指标分别取剩余必选角色的最大值，
    // 加上未占位且非必选的角色里前 freeSlots 名，避免枚举必选角色的笛卡尔积。
    void prepareRequired(const XbbCtx& c, std::vector<RequiredSlot>& slots, uint64_t occupied) const {
        uint64_t reserved = occupied;
        std::array<int, CHARACTER_ID_MAX + 1> slotIndex;
        slotIndex.fill(-1);
        for (int i = 0; i < int(slots.size()); ++i) {
            slotIndex[slots[i].character] = i;
            reserved |= 1ULL << slots[i].character;
        }
        for (int j = 0; j < c.n; ++j) {
            int i = slotIndex[c.grp[j]];
            if (i >= 0) slots[i].candidates.push_back(j);
        }
        if (slots.size() < 2) return;

        int freeSlots = member - std::popcount(reserved);
        auto accumulate = [&](auto value, double XbbRemainder::*field) {
            std::array<double, CHARACTER_ID_MAX + 1> best;
            best.fill(-1e300);
            for (int j = 0; j < c.n; ++j)
                best[c.grp[j]] = std::max(best[c.grp[j]], value(j));

            std::array<double, CHARACTER_ID_MAX + 1> available;
            int n = 0;
            for (int g = 1; g <= CHARACTER_ID_MAX; ++g)
                if (!((reserved >> g) & 1)) available[n++] = best[g];
            std::partial_sort(available.begin(), available.begin() + freeSlots, available.begin() + n, std::greater<>());
            double sum = 0;
            std::array<double, 5> skills{};
            for (int i = 0; i < freeSlots; ++i) {
                sum += available[i];
                skills[i] = available[i];
            }
            int count = freeSlots;
            for (auto it = slots.rbegin(); it != slots.rend(); ++it) {
                it->after.*field = sum;
                sum += best[it->character];
                if (field == &XbbRemainder::s) {
                    it->after.skills = skills;
                    skills[count++] = best[it->character];
                    std::sort(skills.begin(), skills.end(), std::greater<>());
                }
            }
        };
        accumulate([&](int j) { return c.p[j]; }, &XbbRemainder::p);
        accumulate([&](int j) { return c.s[j]; }, &XbbRemainder::s);
        accumulate([&](int j) { return c.b[j]; }, &XbbRemainder::b);
        if (model.hasCut())
            accumulate([&](int j) { return c.w[j]; }, &XbbRemainder::w);
        else if (model.target != RecommendTarget::Skill)
            accumulate([&](int j) { return c.w2P * c.p[j] + c.w2S * c.s[j] + c.w2B * c.b[j]; }, &XbbRemainder::w2);
    }

    void dfsRequired(const XbbCtx& c, XbbNode& nd, const std::vector<RequiredSlot>& slots,
                     size_t qi, uint64_t mask, std::vector<char>& used) {
        if (qi == slots.size()) {
            if (member > nd.k && pruneSuffix(c, nd, 0, member - nd.k, mask)) return;
            dfs(c, nd, 0, mask, used);
            return;
        }
        const auto& slot = slots[qi];
        for (int j : slot.candidates) {
            // 全部角色固定时不会进入自由选卡循环，这里也必须检查预算。
            if (info.isTimeout()) {
                stopped = true;
                return;
            }
            XbbNode ch = nd;
            addCard(c, ch, j);
            int r = member - ch.k;
            if (slots.size() > 1 && r > 0 && strictlyWorse(nodeUB(c, ch, r, slot.after))) continue;
            cur.push_back(c.cd[j]);
            dfsRequired(c, ch, slots, qi + 1, mask | (1ULL << slot.character), used);
            cur.pop_back();
            if (stopped) return;
        }
    }

    void searchCtx(const XbbCtx& c) {
        XbbNode nd{};
        nd.p = honorBonus;
        nd.b = c.constB;
        nd.w = c.wP * honorBonus + c.wB * c.constB;
        uint64_t mask = 0;
        std::vector<char> used(challenge ? c.n : 0, 0);
        cur.clear();
        for (auto& fc : fixedCards) {
            for (int j = 0; j < c.n; ++j)
                if (c.cd[j]->cardId == fc.cardId) {
                    addCard(c, nd, j);
                    cur.push_back(c.cd[j]);
                    if (challenge)
                        used[c.grp[j]] = 1;
                    else
                        mask |= 1ULL << c.grp[j];
                }
        }
        std::vector<RequiredSlot> slots;
        // 挑战模式按卡牌序号分组，不能用来索引按角色的数组；入口已拒绝挑战模式的固定角色
        if (!challenge)
            for (int rc : requiredChars)
                if (!((mask >> rc) & 1)) slots.push_back({rc, {}, {}});
        // 自由队长可能已由固定卡覆盖，也可能占用额外一个名额。
        if (nd.k + int(slots.size()) > member) return;
        if (!slots.empty()) prepareRequired(c, slots, mask);
        dfsRequired(c, nd, slots, 0, mask, used);
    }

    void searchContexts() {
        std::stable_sort(ctxs.begin(), ctxs.end(), [](const XbbCtx& x, const XbbCtx& y) { return x.rootUB > y.rootUB; });
        for (auto& c : ctxs) {
            if (stopped || pruned(c.rootUB)) break;
            finalizeCtx(c);
            searchCtx(c);
        }
    }
};

}  // namespace

void BaseDeckRecommend::findBestCardsXBB(
    int liveType,
    const DeckRecommendConfig& config,
    const std::vector<CardDetail>& cardDetails,
    std::map<int, std::vector<SupportDeckCard>>& supportCards,
    const std::function<Score(const DeckDetail&)>& scoreFunc,
    RecommendCalcInfo& dfsInfo,
    int honorBonus,
    const EventConfig& eventConfig,
    const MusicMeta& musicMeta,
    const std::vector<CardDetail>& fixedCards
) {
    XbbSearch search(*this, deckCalculator, *dataProvider.masterData, liveType, config, cardDetails, supportCards,
                     scoreFunc, dfsInfo, honorBonus, eventConfig, musicMeta, fixedCards);
    search.run();
}
