package CenturionTcbAssumptions {
    doc /* Explicit Trusted Computing Base (TCB) assumptions outside automated proofs. */
    private import CenturionNormativeRef::*;

    requirement def <'CENTURION-TCB-001'> HostBootstrapToolchainTcb {
        @NormativeRef {
            'standard' = "CENTURION-TCB";
            volume = "Host";
            clause = "CENTURION-TCB-001";
            normType = "shall";
        }
        doc /*
         * Host clang++, g++, ld.lld, host OS kernel, and runtime libraries
         * compile and execute cc23 outside automated proofs.
         */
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
        doc /*
         * Physical x86-64 hardware execution semantics and QEMU emulation
         * follow Intel SDM specifications for paging, interrupts, and stack.
         */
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
        doc /*
         * Host clang++, g++, and objdump act solely as black-box external
         * differential oracles and never link into deliverable binaries.
         */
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
        doc /*
         * Manual translation of ISO/IEC 14882:2024, System V AMD64 ABI,
         * Itanium C++ ABI, Intel SDM, and ELF64 prose into formal models
         * is cross-checked by clause tests and differential oracles.
         */
        assume constraint proseToModelFidelity;
    }
}
