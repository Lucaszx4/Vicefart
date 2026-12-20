#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "types.h"
#include "ui_renderer.h"

namespace vf {

struct StoryStatsState {
    // Criminal Profile (0 Jason, 1 Lucia)
    int crimPick[2] = {0, 0};
    float crimScore[2] = {0.0f, 0.0f};
    bool crimLock[2] = {false, false};

    // Relationship Meter (Jason & Lucia)
    int relTarget = 80;
    bool relLock = false;

    // Training Levels (0 Jason, 1 Lucia) — Strength/Cardio/Focus (0-indexed internally, displayed 1-based)
    int trainStrength[2] = {0, 0};
    int trainCardio[2] = {0, 0};
    int trainFocus[2] = {0, 0};
    bool trainLock[2] = {false, false};

    // Exact Wallet & BuckMe Locks
    bool lockWallet = false;
    int64_t lockWalletAmt = 20000;
    bool lockBuckMe = false;
    int64_t lockBuckMeAmt = 100000;
};

class StoryStats {
public:
    explicit StoryStats(UiRenderer& ui);

    void tick(double now);
    void turnOffAll();

    StoryStatsState& state() { return st_; }
    const StoryStatsState& state() const { return st_; }

    // Criminal Profile
    bool criminalSupported() const;
    std::string criminalText(int who) const;
    void applyCriminalProfile(int who, int idx);
    void applyCriminalScore(int who);

    // Relationship
    std::string relationshipText() const;
    void applyRelationship(int points);

    // Training Levels (1.0.2.1 Story VM)
    std::string trainingStatus() const;
    void scanTrainingNow();
    void applyTraining(int who);

    // Exact Wallet / BuckMe / Stash (1.0.2.1 inventory walk + transaction)
    bool walletSupported() const;
    void readBalances(int64_t* cash, int64_t* stash, int64_t* bank, int64_t* total) const;
    void walletAddExact(int64_t amount);
    void walletSetExact(int64_t amount);
    void buckMeDeposit(int64_t amount);
    std::string walletStatusText() const;

    static const std::vector<std::string>& criminalNames();

private:
    void tickLocks(double now);

    UiRenderer& ui_;
    StoryStatsState st_;

    // Criminal lock cache
    float crimLockScore_[2] = {0.0f, 0.0f};
    int crimLockCond_[2] = {0, 0};
    double nextCrimTick_ = 0.0;

    // Relationship lock/grade pending
    int relLockedVal_ = -1;
    bool relGradePending_ = false;
    int relPendingPts_ = 0;
    double relGradeDue_ = 0.0;
    double nextRelTick_ = 0.0;

    // Training scan cache
    uintptr_t trainField_[2] = {0, 0};
    std::string trainStatus_ = "Not scanned yet";
    double nextTrainLock_ = 0.0;

    // Wallet lock timer
    double nextWalletLock_ = 0.0;
    mutable bool walletFaulted_ = false;
};

}  // namespace vf
