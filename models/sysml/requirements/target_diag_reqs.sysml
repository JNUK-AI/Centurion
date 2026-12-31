package CenturionTargetDiagRequirements {
    doc /* Normative requirements for target ABI layout, module DAG, diagnostics, and source locations. */
    private import VanguardNormative::*;
    private import CenturionPipeline::*;

    requirement def <'REQ-SYSV-3.1.2-01'> Lp64PrimitiveDataLayout {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.1.2";
            normType = "shall";
        }
        doc /* DataLayout::lp64 shall define LP64 sizes and alignments for fundamental types. */
        subject target : TargetModule;
    }

    requirement def <'REQ-SYSV-3.2.2-01'> StackAlignmentAndRedZonePolicy {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* DataLayout::lp64 shall enforce 16-byte stack alignment and configurable red-zone size. */
        subject target : TargetModule;
    }

    requirement def <'REQ-SYSV-3.5.1-01'> CodeModelAndTargetProfiles {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo shall provide canonical profiles for kernel, userspace, and Linux host. */
        subject target : TargetModule;
    }

    requirement def <'REQ-ARCH-GATES-01'> VerificationTiers {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* The verification runner shall separate focused development checks from mandatory merge checks. */
    }

    requirement def <'REQ-ARCH-DAG-01'> StrictModuleDependencyDag {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* All compiler cross-module includes shall form a strict DAG matching ModuleDagSpec. */
        subject dag : ModuleDagSpec;
    }

    requirement def <'REQ-ARCH-DIAG-01'> Ste100DiagnosticEngineAndRollback {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Diagnostics";
            clause = "1";
            normType = "shall";
        }
        doc /* DiagnosticsEngine shall record STE100 diagnostics with monotonic error counts and rollback snapshots. */
        subject diag : DiagModule;
    }

    requirement def <'REQ-ARCH-SRC-01'> SourceBufferRegistryAndLocationResolution {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SourceManager";
            clause = "1";
            normType = "shall";
        }
        doc /* SourceManager shall assign file identifiers, clamp byte offsets, and resolve source positions. */
        subject diag : DiagModule;
    }

    requirement def <'REQ-SYSV-3.5.1-02'> KernelHardeningAndNoSseProfileFlags {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo shall record freestanding SSE prohibition, static-guard suppression, builtin suppression, and global stack-protector flags. */
        subject target : TargetModule;
    }

    requirement def <'REQ-SYSV-3.5.1-03'> StackProtectorGuardModeProfileFlags {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo shall record thread-local stack-protector guard selection and resolve freestanding default global guard behaviour. */
        subject target : TargetModule;
    }
}
