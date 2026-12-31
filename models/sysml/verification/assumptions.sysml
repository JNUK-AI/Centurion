package CenturionTcbAssumptions {
    doc /* Explicit Trusted Computing Base (TCB) assumptions outside automated proofs.
       Only full verification supplies merge evidence. Focused runs use local Ninja dependencies for development.
       Host verification bounds independent workers and isolates live boots and bootstrap stages.
       SysML verification accepts prior matrix results only after Vanguard validates their provenance. */
    private import VanguardNormative::*;

    requirement def <'CENTURION-TCB-001'> HostBootstrapToolchainTcb {
        @NormativeRef {
            'standard' = "CENTURION-TCB";
            volume = "Host";
            clause = "CENTURION-TCB-001";
            normType = "shall";
        }
        doc /* The project shall trust host compilers, linkers, kernels, and runtime libraries outside automated proofs. */
        assume constraint hostCompilerCorrectness;
        assume constraint hostLinkerAndRuntimeIntegrity;
    }

    requirement def <'CENTURION-TCB-002'> TargetHardwareAndQemuTcb {
        @NormativeRef {
            'standard' = "CENTURION-TCB";
            volume = "Hardware";
            clause = "CENTURION-TCB-002";
            normType = "shall";
        }
        doc /* The target hardware and QEMU shall follow Intel SDM paging, interrupt, and stack semantics. */
        assume constraint x86HardwareSemantics;
        assume constraint qemuEmulationFidelity;
    }

    requirement def <'CENTURION-TCB-003'> ExternalDifferentialOraclesTcb {
        @NormativeRef {
            'standard' = "CENTURION-TCB";
            volume = "Oracles";
            clause = "CENTURION-TCB-003";
            normType = "shall";
        }
        doc /* External host compilers and objdump shall act solely as black-box differential oracles without linking. */
        assume constraint oracleAbiConformance;
        assume constraint disassemblerAccuracy;
    }

    requirement def <'CENTURION-TCB-004'> NormativeProseTranslationTcb {
        @NormativeRef {
            'standard' = "CENTURION-TCB";
            volume = "Specification";
            clause = "CENTURION-TCB-004";
            normType = "shall";
        }
        doc /* Clause tests and differential oracles shall verify manual translations of normative specification prose. */
        assume constraint proseToModelFidelity;
    }
}
