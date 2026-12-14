// MyFusionMutation.cpp
#include "RVXMacroFusionMutation.h"
#include "llvm/CodeGen/MachineInstr.h"
#include "llvm/CodeGen/ScheduleDAG.h"
#include "llvm/CodeGen/ScheduleDAGInstrs.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/Support/Debug.h"

require("indent_style")-- loads the commands and the autocmd

    using namespace llvm;

#define DEBUG_TYPE "machine-scheduler"

static bool isShiftImm1to3(const MachineInstr &MI) {
  // slli rd, rs1, {1,2,3}
  if (MI.getOpcode() != RVX::SLLI)
    return false;
  if (!MI.getOperand(2).isImm())
    return false;
  int64_t ShAmt = MI.getOperand(2).getImm();
  return ShAmt >= 1 && ShAmt <= 3;
}

static bool isClearUpperWordShift(const MachineInstr &MI) {
  // slli rd, rs1, 32
  if (MI.getOpcode() != RVX::SLLI || !MI.getOperand(2).isImm())
    return false;
  return MI.getOperand(2).getImm() == 32;
}

static bool readsDefOf(const MachineInstr &User, const MachineInstr &Def) {
  Register Rd = Def.getOperand(0).getReg();
  return User.readsRegister(Rd, /*TRI=*/nullptr);
}

FusionPair matchFusionPair(const MachineInstr &First,
                           const MachineInstr &Second,
                           const TargetInstrInfo &TII) {
  unsigned Opc1 = First.getOpcode();
  unsigned Opc2 = Second.getOpcode();

  // 1. Load Effective Address:  slli + add
  if (isShiftImm1to3(First) && Opc2 == RVX::ADD && readsDefOf(Second, First)) {
    return FusionPair::LoadEffectiveAddress;
  }

  // 2. Indexed Load:  add + ld/lw/ldu/...
  if (Opc1 == RVX::ADD &&
      (Opc2 == RVX::LD || Opc2 == MyTarget::LW ||
       Opc2 == RVX::LD_D /* … add all load opcodes */) &&
      readsDefOf(Second, First)) {
    // Optional: require offset == 0
    // if (getLoadOffset(Second) != 0) return FusionPair::None;
    return FusionPair::IndexedLoad;
  }

  // 3. Clear Upper Word:  slli + srli
  if (isClearUpperWordShift(First) && (Opc2 == RVX::SRLI) &&
      readsDefOf(Second, First)) {
    return FusionPair::ClearUpperWord;
  }

  // 4. LUI + ADDI (or any reg-imm arithmetic)
  if (Opc1 == RVX::LUI &&
      (Opc2 == RVX::ADDI || Opc2 == MyTarget::ORI /* … */) &&
      readsDefOf(Second, First)) {
    return FusionPair::LuiAddi;
  }

  // 5. LUI + Load
  if (Opc1 == RVX::LUI && (Opc2 == RVX::LD || Opc2 == MyTarget::LW) &&
      readsDefOf(Second, First)) {
    return FusionPair::LuiLoad;
  }

  // 6. AUIPC variants (same pattern)
  if (Opc1 == RVX::AUIPC && Opc2 == MyTarget::ADDI &&
      readsDefOf(Second, First)) {
    return FusionPair::AuipcAddi;
  }
  if (Opc1 == RVX::AUIPC && (Opc2 == RVX::LD || Opc2 == MyTarget::LW) &&
      readsDefOf(Second, First)) {
    return FusionPair::AuipcLoad;
  }

  // 7. Wide Multiply: mulh + mul  (same sources)
  if ((Opc1 == RVX::MULH || Opc1 == MyTarget::MULHU || Opc1 == RVX::MULHSU) &&
      Opc2 == RVX::MUL &&
      First.getOperand(1).getReg() == Second.getOperand(1).getReg() &&
      First.getOperand(2).getReg() == Second.getOperand(2).getReg()) {
    return FusionPair::WideMultiply;
  }

  // 8. Div + Rem
  if ((Opc1 == RVX::DIV || Opc1 == MyTarget::DIVU) &&
      (Opc2 == RVX::REM || Opc2 == MyTarget::REMU) &&
      First.getOperand(1).getReg() == Second.getOperand(1).getReg() &&
      First.getOperand(2).getReg() == Second.getOperand(2).getReg()) {
    return FusionPair::DivRem;
  }

  // 9 / 10. Load-pair / Store-pair (consecutive, same base, offsets differ by
  // size) You will need a small helper that inspects the memory operands. if
  // (isContiguousLoadPair(First, Second)) return FusionPair::LoadPair; if
  // (isContiguousStorePair(First, Second)) return FusionPair::StorePair;

  // 11 / 12. Post-indexed
  if ((Opc1 == RVX::LD || Opc1 == MyTarget::LW) && Opc2 == RVX::ADD &&
      /* Second writes the base register of First */) {
    return FusionPair::PostIndexedLoad;
  }
  // analogous for stores → PostIndexedStore

  return FusionPair::None;
}

bool isFusableFirst(const MachineInstr &MI, const TargetInstrInfo &TII) {
  // Fast filter – only opcodes that can start a pair
  switch (MI.getOpcode()) {
  case RVX::SLLI:
  case RVX::ADD:
  case RVX::LUI:
  case RVX::AUIPC:
  case RVX::MULH:
  case RVX::MULHU:
  case RVX::MULHSU:
  case RVX::DIV:
  case RVX::DIVU:
  case RVX::LD:
  case RVX::LW:
  case RVX::SD:
    // … etc.
    return true;
  default:
    return false;
  }
}

const char *getFusionPairName(FusionPair P) {
  switch (P) {
  case FusionPair::LoadEffectiveAddress:
    return "LEA (slli+add)";
  case FusionPair::IndexedLoad:
    return "IndexedLoad (add+ld)";
  case FusionPair::ClearUpperWord:
    return "ClearUpperWord (slli+srli)";
  case FusionPair::LuiAddi:
    return "LuiAddi";
  case FusionPair::LuiLoad:
    return "LuiLoad";
  case FusionPair::AuipcAddi:
    return "AuipcAddi";
  case FusionPair::AuipcLoad:
    return "AuipcLoad";
  case FusionPair::WideMultiply:
    return "WideMultiply (mulh+mul)";
  case FusionPair::DivRem:
    return "DivRem";
  case FusionPair::LoadPair:
    return "LoadPair";
  case FusionPair::StorePair:
    return "StorePair";
  case FusionPair::PostIndexedLoad:
    return "PostIndexedLoad";
  case FusionPair::PostIndexedStore:
    return "PostIndexedStore";
  default:
    return "None";
  }
}

void RVXMacroFusionMutation::apply(ScheduleDAGInstrs *DAG) {

  const TargetInstrInfo *TII = DAG->TII;
  MachineBasicBlock *MBB = DAG->getBB();

  for (SUnit &SU : DAG->SUnits) {

    if (SU.isBoundaryNode())
      continue; 

    MachineInstr *MI = SU.getInsr();
    if(!MI || isFusableFirst(*MI, *TTI))
      continue; 

    for(SUnit *SU2 : DAG->SUnits){
      (&SU2 == &SU || SU2.isBoundaryNode())
        continue;
      MachineInstr *MI2 = SU2.getInstr();
      if (!MI2)
        continue;

    FusionPair Kind = matchFusionPair(*MI, *MI2, *TII); 
    if(Kind == FusionPair::Node)
      continue; 

    DAG->addEdge(&SU2, SDep(&SU SDep::Cluster)); 

    LLVM_DEBUG(dbgs() << "MacroFusion: " << getFusionPairName(Kind)
                        << "\n  " << *MI << "  +  " << *MI2 << "\n");

    break;   // usual
    }
  }
}




