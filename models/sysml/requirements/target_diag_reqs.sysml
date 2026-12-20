package CenturionTargetDiagRequirements {
    doc /* Normative requirements for target ABI layout, module DAG, diagnostics, and source locations. */
    private import ScalarValues::*;
    private import CenturionNormativeRef::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-SYSV-3.1.2-01'> Lp64PrimitiveDataLayout {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.1.2";
            normType = "shall";
        }
        doc /*
         * DataLayout::lp64 shall define LP64 sizes and alignments:
         * pointer 8/8, int 4/4, long 8/8, and bool 1/1 bytes.
         */
        subject target : TargetModule;
    }

    requirement def <'REQ-SYSV-3.2.2-01'> StackAlignmentAndRedZonePolicy {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /*
         * DataLayout::lp64 shall require 16-byte stack alignment and set the
         * red zone to 0 bytes when disabled or 128 bytes when enabled.
         */
        subject target : TargetModule;
    }

    requirement def <'REQ-SYSV-3.5.1-01'> CodeModelAndTargetProfiles {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /*
         * TargetInfo shall provide canonical profiles for victorios kernel
         * (FreestandingKernel, Kernel code model, red zone off), victorios
         * userspace (HostedUserspace, Small code model), and Linux host.
         */
        subject target : TargetModule;
    }

    requirement def <'REQ-ARCH-DAG-01'> StrictModuleDependencyDag {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * All cross-module includes across the nine compiler modules shall
         * form a strict Directed Acyclic Graph matching ModuleDagSpec.
         */
        subject dag : ModuleDagSpec;
    }

    requirement def <'REQ-ARCH-DIAG-01'> Ste100DiagnosticEngineAndRollback {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Diagnostics";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * DiagnosticsEngine shall record ASD-STE100 diagnostics, track error
         * counts monotonically, and support snapshot/restore rollback without
         * underflow.
         */
        subject diag : DiagModule;
    }

    requirement def <'REQ-ARCH-SRC-01'> SourceBufferRegistryAndLocationResolution {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SourceManager";
            clause = "1";
            normType = "shall";
        }
        doc /*
         * SourceManager shall assign one-based file identifiers, clamp byte
         * offsets within buffer bounds, and resolve one-based line and column
         * positions safely.
         */
        subject diag : DiagModule;
    }
}
