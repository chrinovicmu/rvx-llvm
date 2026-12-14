#ifndef LLVM_LIB_TARGET_RVX_RVXMACROFUSIONMUTATION_H
#define LLVM_LIB_TARGET_RVX_RVXMACROFUSIONMUTATION_H

#include "llvm/CodeGen/ScheduleDAGMutation.h"
#include "llvm/CodeGen/MachineScheduler.h"
#include "llvm/CodeGen/TargetInstrInfo.h"


namespace llvm {

enum class FusionPair {
  None = 0,

  // From the paper (Table IV + section D)
  LoadEffectiveAddress,   // slli + add          (LEA)
  IndexedLoad,            // add  + ld/lw/...
  ClearUpperWord,         // slli + srli         (and the shifted variant)
  LuiAddi,                // lui  + addi (or any reg-imm)
  LuiLoad,                // lui  + ld/lw
  AuipcAddi,              // auipc + addi
  AuipcLoad,              // auipc + ld
  WideMultiply,           // mulh + mul
  DivRem,                 // div  + rem
  LoadPair,               // ld   + ld   (contiguous)
  StorePair,              // sd   + sd
  PostIndexedLoad,        // ld   + add
  PostIndexedStore,       // sd   + add
  First = LoadEffectiveAddress, 
  Last = PostIndexedStore
}; 


/// Returns the FusionPair that First + Second form, or FusionPair::None.
FusionPair matchFusionPair(const MachineInstr &First,
                           const MachineInstr &Second,
                           const TargetInstrInfo &TII);

/// True if MI can be the *first* instruction of any supported pair.
bool isFusableFirst(const MachineInstr &MI, const TargetInstrInfo &TII);

/// True if First and Second form a legal fusion pair.
inline bool isFusablePair(const MachineInstr &First,
                          const MachineInstr &Second,
                          const TargetInstrInfo &TII) {
  return matchFusionPair(First, Second, TII) != FusionPair::None;
}

/// Optional: human-readable name (useful for debug)
const char *getFusionPairName(FusionPair P);

class RVXMacroFusionMutation : public ScheduleDAGMutation
public:
    void apply(ScheduleDAGMutation *DAG) override; 
}; 

} 
