package StandardTcbAssumptions {
    doc /* Explicit Trusted Computing Base (TCB) assumptions outside automated proofs. */
    private import StandardNormativeRef::*;

    requirement def <'STANDARD-TCB-001'> HostBootstrapToolchainTcb {
        @NormativeRef {
            'standard' = "STANDARD-TCB";
            volume = "Host";
            clause = "STANDARD-TCB-001";
            normType = "shall";
        }
        doc /*
         * Host clang++, g++, ld.lld, host OS kernel, and runtime libraries
         * compile and execute posixcc outside automated proofs.
         */
        assume constraint hostCompilerCorrectness;
        assume constraint hostLinkerAndRuntimeIntegrity;
    }

    requirement def <'STANDARD-TCB-002'> TargetHardwareAndQemuTcb {
        @NormativeRef {
            'standard' = "STANDARD-TCB";
            volume = "Hardware";
            clause = "STANDARD-TCB-002";
            normType = "shall";
        }
        doc /*
         * Physical x86-64 hardware execution semantics and QEMU emulation
         * follow Intel SDM specifications for paging, interrupts, and stack.
         */
        assume constraint x86HardwareSemantics;
        assume constraint qemuEmulationFidelity;
    }

    requirement def <'STANDARD-TCB-003'> ExternalDifferentialOraclesTcb {
        @NormativeRef {
            'standard' = "STANDARD-TCB";
            volume = "Oracles";
            clause = "STANDARD-TCB-003";
            normType = "shall";
        }
        doc /*
         * Host clang++, g++, and objdump act solely as black-box external
         * differential oracles and never link into deliverable binaries.
         */
        assume constraint oracleAbiConformance;
        assume constraint disassemblerAccuracy;
    }

    requirement def <'STANDARD-TCB-004'> NormativeProseTranslationTcb {
        @NormativeRef {
            'standard' = "STANDARD-TCB";
            volume = "Specification";
            clause = "STANDARD-TCB-004";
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
