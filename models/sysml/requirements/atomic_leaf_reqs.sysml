package CenturionAtomicLeafRequirements {
    doc /* Atomic single-file leaf requirements decomposed from parent contracts. */
    private import VanguardNormative::*;

    requirement def <'REQ-ABI-ITANIUM-03-L01'> REQABIITANIUM03L01 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIR.hpp shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L02'> REQABIITANIUM03L02 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 2 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L03'> REQABIITANIUM03L03 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 3 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L04'> REQABIITANIUM03L04 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 4 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L05'> REQABIITANIUM03L05 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 5 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L06'> REQABIITANIUM03L06 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 6 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L07'> REQABIITANIUM03L07 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 7 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L08'> REQABIITANIUM03L08 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 8 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L09'> REQABIITANIUM03L09 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 9 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L10'> REQABIITANIUM03L10 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L11'> REQABIITANIUM03L11 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L12'> REQABIITANIUM03L12 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L13'> REQABIITANIUM03L13 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L14'> REQABIITANIUM03L14 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* SSAOptimizer.cpp shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ARCH-AST-01-L01'> REQARCHAST01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parser";
            clause = "1";
            normType = "shall";
        }
        doc /* ASTVerifier.hpp shall satisfy REQ-ARCH-AST-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-AST-01-L02'> REQARCHAST01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parser";
            clause = "1";
            normType = "shall";
        }
        doc /* ASTVerifier.cpp shall satisfy REQ-ARCH-AST-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DAG-01-L01'> REQARCHDAG01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* pipeline.sysml shall satisfy REQ-ARCH-DAG-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DAG-01-L02'> REQARCHDAG01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* dag_check.py shall satisfy REQ-ARCH-DAG-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-GATES-01-L01'> REQARCHGATES01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* The merge command shall execute all fourteen engineering gates with dependency validation for cached AST results before it reports success. */
    }

    requirement def <'REQ-ARCH-GATES-01-L02'> REQARCHGATES01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* Development tiers shall report their elapsed time separately from merge verification. */
    }

    requirement def <'REQ-ARCH-GATES-01-L03'> REQARCHGATES01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* Focused verification shall select unit tests that depend on changed compiler inputs. */
    }

    requirement def <'REQ-ARCH-GATES-01-L04'> REQARCHGATES01L04 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* Unmapped changes shall retain all tests in the requested tier. */
    }

    requirement def <'REQ-ARCH-GATES-01-L05'> REQARCHGATES01L05 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* Merge verification shall supply only the current standard CTest run as evidence for designated live smoke checks. */
    }

    requirement def <'REQ-ARCH-GATES-01-L06'> REQARCHGATES01L06 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Pipeline";
            clause = "1";
            normType = "shall";
        }
        doc /* Bootstrap verification shall validate cached inputs and repeat both links, both smoke tests and the fixed-point comparison. */
    }

    requirement def <'REQ-ARCH-DIAG-01-L01'> REQARCHDIAG01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Diagnostics";
            clause = "1";
            normType = "shall";
        }
        doc /* Diagnostics.hpp slice 1 shall satisfy REQ-ARCH-DIAG-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DIAG-01-L02'> REQARCHDIAG01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Diagnostics";
            clause = "1";
            normType = "shall";
        }
        doc /* Diagnostics.hpp slice 2 shall satisfy REQ-ARCH-DIAG-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DIAG-01-L03'> REQARCHDIAG01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Diagnostics";
            clause = "1";
            normType = "shall";
        }
        doc /* Diagnostics.cpp shall satisfy REQ-ARCH-DIAG-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DRV-01-L01'> REQARCHDRV01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "1";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-ARCH-DRV-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DRV-01-L02'> REQARCHDRV01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "1";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-ARCH-DRV-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-DRV-01-L03'> REQARCHDRV01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "1";
            normType = "shall";
        }
        doc /* main.cpp shall satisfy REQ-ARCH-DRV-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L01'> REQARCHHIR01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 1 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L02'> REQARCHHIR01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 2 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L03'> REQARCHHIR01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 3 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L04'> REQARCHHIR01L04 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 4 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L05'> REQARCHHIR01L05 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 5 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L06'> REQARCHHIR01L06 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 6 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L07'> REQARCHHIR01L07 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 7 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L08'> REQARCHHIR01L08 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIR.hpp slice 8 shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L09'> REQARCHHIR01L09 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L10'> REQARCHHIR01L10 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L11'> REQARCHHIR01L11 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L12'> REQARCHHIR01L12 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L13'> REQARCHHIR01L13 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIRVerifier.hpp shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-HIR-01-L14'> REQARCHHIR01L14 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "HIR";
            clause = "1";
            normType = "shall";
        }
        doc /* HIRVerifier.cpp shall satisfy REQ-ARCH-HIR-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-OPT-01-L01'> REQARCHOPT01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSAOptimizer";
            clause = "1";
            normType = "shall";
        }
        doc /* SSAOptimizer.hpp slice 1 shall satisfy REQ-ARCH-OPT-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-OPT-01-L02'> REQARCHOPT01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSAOptimizer";
            clause = "1";
            normType = "shall";
        }
        doc /* SSAOptimizer.hpp slice 2 shall satisfy REQ-ARCH-OPT-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-OPT-01-L03'> REQARCHOPT01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSAOptimizer";
            clause = "1";
            normType = "shall";
        }
        doc /* SSAOptimizer.cpp shall satisfy REQ-ARCH-OPT-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SEMA-01-L01'> REQARCHSEMA01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Sema";
            clause = "1";
            normType = "shall";
        }
        doc /* Sema.hpp slice 1 shall satisfy REQ-ARCH-SEMA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SEMA-01-L02'> REQARCHSEMA01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Sema";
            clause = "1";
            normType = "shall";
        }
        doc /* Sema.hpp slice 2 shall satisfy REQ-ARCH-SEMA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SEMA-01-L03'> REQARCHSEMA01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Sema";
            clause = "1";
            normType = "shall";
        }
        doc /* Sema.hpp slice 3 shall satisfy REQ-ARCH-SEMA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SEMA-01-L04'> REQARCHSEMA01L04 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Sema";
            clause = "1";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-ARCH-SEMA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SRC-01-L01'> REQARCHSRC01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SourceManager";
            clause = "1";
            normType = "shall";
        }
        doc /* SourceManager.hpp slice 1 shall satisfy REQ-ARCH-SRC-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SRC-01-L02'> REQARCHSRC01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SourceManager";
            clause = "1";
            normType = "shall";
        }
        doc /* SourceManager.hpp slice 2 shall satisfy REQ-ARCH-SRC-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SRC-01-L03'> REQARCHSRC01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SourceManager";
            clause = "1";
            normType = "shall";
        }
        doc /* SourceManager.cpp shall satisfy REQ-ARCH-SRC-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SSA-01-L01'> REQARCHSSA01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /* SSA.hpp slice 1 shall satisfy REQ-ARCH-SSA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SSA-01-L02'> REQARCHSSA01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /* SSA.hpp slice 2 shall satisfy REQ-ARCH-SSA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SSA-01-L03'> REQARCHSSA01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /* SSA.cpp shall satisfy REQ-ARCH-SSA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SSA-01-L04'> REQARCHSSA01L04 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /* SSAVerifier.hpp shall satisfy REQ-ARCH-SSA-01 contract requirements. */
    }

    requirement def <'REQ-ARCH-SSA-01-L05'> REQARCHSSA01L05 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "1";
            normType = "shall";
        }
        doc /* SSAVerifier.cpp shall satisfy REQ-ARCH-SSA-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-01-L01'> REQCPP231001L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-CPP23-10-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-01-L02'> REQCPP231001L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-10-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-02-L01'> REQCPP231002L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 10.7";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-CPP23-10-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-02-L02'> REQCPP231002L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 10.7";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-10-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-03-L01'> REQCPP231003L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 9.11";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-10-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-03-L02'> REQCPP231003L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 9.11";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-10-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-03-L03'> REQCPP231003L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 9.11";
            normType = "shall";
        }
        doc /* ParserDecl.cpp shall satisfy REQ-CPP23-10-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-10-03-L04'> REQCPP231003L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "10.1 / 9.11";
            normType = "shall";
        }
        doc /* run_conformance.py shall satisfy REQ-CPP23-10-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-01-L01'> REQCPP231101L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11";
            normType = "shall";
        }
        doc /* A lambda in a member function shall retain the private access granted to the enclosing class. */
    }

    requirement def <'REQ-CPP23-11-01-L02'> REQCPP231101L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11";
            normType = "shall";
        }
        doc /* Sema.hpp slice 2 shall satisfy REQ-CPP23-11-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-01-L03'> REQCPP231101L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11";
            normType = "shall";
        }
        doc /* Sema.hpp slice 3 shall satisfy REQ-CPP23-11-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-02-L01'> REQCPP231102L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* The parser shall reject prohibited explicit object parameter declarations. */
    }

    requirement def <'REQ-CPP23-11-02-L02'> REQCPP231102L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* Defaulted assignment shall use the explicit object parameter as the destination for each member assignment. */
    }

    requirement def <'REQ-CPP23-11-02-L03'> REQCPP231102L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* The analyser shall respect receiver qualifiers when it selects explicit object methods. */
    }

    requirement def <'REQ-CPP23-11-02-L04'> REQCPP231102L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* Template deduction shall consider explicit object arguments when the compiler checks associated constraints. */
    }

    requirement def <'REQ-CPP23-11-02-L05'> REQCPP231102L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-11-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-02-L06'> REQCPP231102L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-11-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-02-L07'> REQCPP231102L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-11-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-02-L08'> REQCPP231102L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* The compiler shall pass explicit object arguments according to the declared parameter type. */
    }

    requirement def <'REQ-CPP23-11-02-L09'> REQCPP231102L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-11-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-02-L10'> REQCPP231102L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 11.10";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-11-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-03-L01'> REQCPP231103L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-11-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-03-L02'> REQCPP231103L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* Default initialisation shall supply each omitted argument of the selected constructor. */
    }

    requirement def <'REQ-CPP23-11-03-L03'> REQCPP231103L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-11-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-03-L04'> REQCPP231103L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-11-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-03-L05'> REQCPP231103L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-11-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-11-03-L06'> REQCPP231103L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "11.4 / 9.4";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-11-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L01'> REQCPP231201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L02'> REQCPP231201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L03'> REQCPP231201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* Overload.hpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L04'> REQCPP231201L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L10'> REQCPP231201L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* Call resolution shall consider function objects with qualified global names. */
    }

    requirement def <'REQ-CPP23-12-01-L05'> REQCPP231201L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* SemaOverload.cpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L11'> REQCPP231201L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* Overload ranking shall retain braced arguments for initialiser list conversions. */
    }

    requirement def <'REQ-CPP23-12-01-L06'> REQCPP231201L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L07'> REQCPP231201L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L08'> REQCPP231201L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-01-L09'> REQCPP231201L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.6";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-03-L01'> REQCPP231203L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.4";
            normType = "shall";
        }
        doc /* Overload.hpp shall satisfy REQ-CPP23-12-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-03-L02'> REQCPP231203L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.4";
            normType = "shall";
        }
        doc /* SemaOverload.cpp shall satisfy REQ-CPP23-12-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-03-L03'> REQCPP231203L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2 / 12.4";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-12-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-12-03-L04'> REQCPP231203L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[expr.spaceship]";
            normType = "shall";
        }
        doc /* Built-in three-way comparison shall reject null pointer literals as ordered operands. */
    }

    requirement def <'REQ-CPP23-12-03-L05'> REQCPP231203L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[over.match.oper]";
            normType = "shall";
        }
        doc /* Overload resolution shall exclude rewritten equality candidates that have a corresponding inequality operator. */
    }

    requirement def <'REQ-CPP23-12-03-L06'> REQCPP231203L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[class.compare.default]";
            normType = "shall";
        }
        doc /* The analyser shall delete defaulted primary comparisons for classes with reference members or variant members. */
    }

    requirement def <'REQ-CPP23-12-03-L07'> REQCPP231203L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[class.eq]";
            normType = "shall";
        }
        doc /* The analyser shall reject invalid parameter and result types for defaulted member equality operators. */
    }

    requirement def <'REQ-CPP23-12-03-L08'> REQCPP231203L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[class.compare.default]";
            normType = "shall";
        }
        doc /* The analyser shall permit unused deleted defaulted comparisons without analysing a missing body. */
    }

    requirement def <'REQ-CPP23-12-03-L09'> REQCPP231203L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[class.compare.default]";
            normType = "shall";
        }
        doc /* The compiler shall determine deletion of defaulted friend comparisons before overload resolution for class template instances. */
    }

    requirement def <'REQ-CPP23-12.2-01-L01'> REQCPP2312201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2";
            normType = "shall";
        }
        doc /* Overload.hpp shall satisfy REQ-CPP23-12.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-12.2-01-L02'> REQCPP2312201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2";
            normType = "shall";
        }
        doc /* Reference binding shall consider conversion functions that return a compatible lvalue reference. */
    }

    requirement def <'REQ-CPP23-12.2-01-L04'> REQCPP2312201L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2";
            normType = "shall";
        }
        doc /* Conversion traits shall consider viable implicit constructor templates. */
    }

    requirement def <'REQ-CPP23-12.2-01-L03'> REQCPP2312201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "12.2";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-12.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L01'> REQCPP231303L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* Template binding shall retain the signedness and width of each declared 32-bit or 64-bit integer template argument. */
    }

    requirement def <'REQ-CPP23-13-03-L02'> REQCPP231303L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* Template substitution shall retain all bits of a 32-bit or 64-bit integer argument in cloned expressions. */
    }

    requirement def <'REQ-CPP23-13-03-L03'> REQCPP231303L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 3 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L04'> REQCPP231303L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 4 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L05'> REQCPP231303L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 5 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L17'> REQCPP231303L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* Cloned integer expressions shall preserve the declared signedness of 32-bit and 64-bit template arguments. */
    }

    requirement def <'REQ-CPP23-13-03-L06'> REQCPP231303L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 6 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L07'> REQCPP231303L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 7 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L08'> REQCPP231303L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 8 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L09'> REQCPP231303L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 9 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L10'> REQCPP231303L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 10 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L11'> REQCPP231303L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7-01-L01'> REQCPP2313701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* Type.hpp shall satisfy REQ-CPP23-13.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7-01-L02'> REQCPP2313701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* The parser shall distinguish qualified non-type parameter types from concept names. */
    }

    requirement def <'REQ-CPP23-13.7-01-L09'> REQCPP2313701L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* Constructor template declarations shall preserve explicit specifiers. */
    }

    requirement def <'REQ-CPP23-13.7-01-L03'> REQCPP2313701L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-13.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7-01-L04'> REQCPP2313701L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-13.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7-01-L05'> REQCPP2313701L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* The compiler shall select the matching explicit function specialisation for a concrete template argument list. */
    }

    requirement def <'REQ-CPP23-13.7-01-L10'> REQCPP2313701L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* Variable templates shall retain dependent patterns for partial specialisation matching. */
    }

    requirement def <'REQ-CPP23-13.7-01-L06'> REQCPP2313701L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-13.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7-01-L07'> REQCPP2313701L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* ASTDecl.hpp shall satisfy REQ-CPP23-13.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7-01-L08'> REQCPP2313701L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.2 / 13.7";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-13.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L01'> REQCPP231377301L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-13.7.7.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L02'> REQCPP231377301L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-13.7.7.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L03'> REQCPP231377301L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-13.7.7.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L04'> REQCPP231377301L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* Sema.hpp slice 4 shall satisfy REQ-CPP23-13.7.7.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L05'> REQCPP231377301L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* Sema.hpp slice 5 shall satisfy REQ-CPP23-13.7.7.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L07'> REQCPP231377301L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* Overload resolution shall discard candidates when substituted return types fail during type resolution. */
    }

    requirement def <'REQ-CPP23-13.7.7.3-01-L06'> REQCPP231377301L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7.7.3";
            normType = "shall";
        }
        doc /* Template definition lookup shall recognise local type aliases in functional casts. */
    }

    requirement def <'REQ-CPP23-13.8-01-L01'> REQCPP2313801L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-13.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.8-01-L02'> REQCPP2313801L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-13.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.8-01-L03'> REQCPP2313801L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 13.10";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-13.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-13.8-01-L04'> REQCPP2313801L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 13.10";
            normType = "shall";
        }
        doc /* SemaLookup.cpp shall satisfy REQ-CPP23-13.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L01'> REQCPP231401L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L02'> REQCPP231401L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L03'> REQCPP231401L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L04'> REQCPP231401L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L05'> REQCPP231401L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* SSA.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L06'> REQCPP231401L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L07'> REQCPP231401L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* cxxabi_runtime.cpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L08'> REQCPP231401L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* HIR.hpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L09'> REQCPP231401L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* SSA.hpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-01-L10'> REQCPP231401L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall satisfy REQ-CPP23-14-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L01'> REQCPP231402L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L02'> REQCPP231402L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L03'> REQCPP231402L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L04'> REQCPP231402L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L05'> REQCPP231402L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* SSA.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L06'> REQCPP231402L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* Exception handlers shall preserve the nonvolatile general-purpose registers after an unwind. */
    }

    requirement def <'REQ-CPP23-14-02-L07'> REQCPP231402L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-02-L08'> REQCPP231402L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.1 / 14.6";
            normType = "shall";
        }
        doc /* cxxabi_runtime.cpp shall satisfy REQ-CPP23-14-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-03-L01'> REQCPP231403L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-14-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-03-L02'> REQCPP231403L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /* ParserDecl.cpp shall satisfy REQ-CPP23-14-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-03-L03'> REQCPP231403L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-14-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-03-L04'> REQCPP231403L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /* HIRStmtCoroUtil.cpp shall satisfy REQ-CPP23-14-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-14-03-L05'> REQCPP231403L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "14.5 / 9.5.4";
            normType = "shall";
        }
        doc /* cxxabi_runtime.cpp shall satisfy REQ-CPP23-14-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-01-L01'> REQCPP231501L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /* Preprocessor.hpp slice 1 shall satisfy REQ-CPP23-15-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-01-L02'> REQCPP231501L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /* Preprocessor.hpp slice 2 shall satisfy REQ-CPP23-15-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-01-L03'> REQCPP231501L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /* Preprocessor.hpp slice 3 shall satisfy REQ-CPP23-15-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-01-L04'> REQCPP231501L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-15-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-01-L05'> REQCPP231501L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15";
            normType = "shall";
        }
        doc /* The preprocessor shall record every included header for dependency tracking, including headers that emit no tokens. */
    }

    requirement def <'REQ-CPP23-15-02-L01'> REQCPP231502L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Preprocessor.hpp slice 1 shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L02'> REQCPP231502L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Preprocessor.hpp slice 2 shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L03'> REQCPP231502L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L04'> REQCPP231502L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Type.hpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L05'> REQCPP231502L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L06'> REQCPP231502L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L07'> REQCPP231502L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L08'> REQCPP231502L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L09'> REQCPP231502L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L10'> REQCPP231502L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* SemaOverload.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L11'> REQCPP231502L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L12'> REQCPP231502L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L13'> REQCPP231502L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L14'> REQCPP231502L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L15'> REQCPP231502L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L16'> REQCPP231502L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L17'> REQCPP231502L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L18'> REQCPP231502L18 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-02-L19'> REQCPP231502L19 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.11";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-15-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-03-L01'> REQCPP231503L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /* SourceManager.hpp shall satisfy REQ-CPP23-15-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-03-L02'> REQCPP231503L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /* SourceManager.cpp shall satisfy REQ-CPP23-15-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-03-L03'> REQCPP231503L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /* Preprocessor.hpp shall satisfy REQ-CPP23-15-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-03-L04'> REQCPP231503L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-15-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-15-03-L05'> REQCPP231503L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "15.1 / 15.5";
            normType = "shall";
        }
        doc /* Diagnostics.hpp shall satisfy REQ-CPP23-15-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-16-01-L01'> REQCPP231601L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16 / 17.3.2";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-16-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-16-01-L02'> REQCPP231601L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16 / 17.3.2";
            normType = "shall";
        }
        doc /* stdlib __detail/__config.hpp shall satisfy REQ-CPP23-16-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L01'> REQCPP231701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L18'> REQCPP231701L18 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[numeric.limits]";
            normType = "shall";
        }
        doc /* Extended integer limits shall represent the complete signed and unsigned ranges. */
    }

    requirement def <'REQ-CPP23-17-01-L17'> REQCPP231701L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[cstdint.syn]";
            normType = "shall";
        }
        doc /* Extended integer aliases shall retain both words during arithmetic and comparisons. */
    }

    requirement def <'REQ-CPP23-17-01-L02'> REQCPP231701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib cstddef shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L03'> REQCPP231701L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* The integer header shall provide exact, fast and minimum-width unsigned types for random engine results. */
    }

    requirement def <'REQ-CPP23-17-01-L04'> REQCPP231701L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib cfloat shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L05'> REQCPP231701L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib climits shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L06'> REQCPP231701L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib limits shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L07'> REQCPP231701L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib stdfloat shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L08'> REQCPP231701L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib new shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L09'> REQCPP231701L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib typeinfo shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L10'> REQCPP231701L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib source_location shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L11'> REQCPP231701L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib exception shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L12'> REQCPP231701L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib initializer_list shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L13'> REQCPP231701L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib compare shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L14'> REQCPP231701L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib coroutine shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L15'> REQCPP231701L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib cstdarg shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-01-L16'> REQCPP231701L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib cstdlib shall satisfy REQ-CPP23-17-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L01'> REQCPP231702L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib csetjmp shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L02'> REQCPP231702L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib csignal shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L03'> REQCPP231702L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib compare shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L04'> REQCPP231702L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib source_location shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L05'> REQCPP231702L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib stdfloat shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L06'> REQCPP231702L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib limits shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L07'> REQCPP231702L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib exception shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-17-02-L08'> REQCPP231702L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "17";
            normType = "shall";
        }
        doc /* stdlib typeinfo shall satisfy REQ-CPP23-17-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-18-02-L01'> REQCPP231802L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "18";
            normType = "shall";
        }
        doc /* stdlib concepts shall satisfy REQ-CPP23-18-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-18-02-L03'> REQCPP231802L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "18";
            normType = "shall";
        }
        doc /* stdlib concepts shall test default initialisation with zero constructor arguments. */
    }

    requirement def <'REQ-CPP23-18-02-L02'> REQCPP231802L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "18";
            normType = "shall";
        }
        doc /* stdlib compare shall satisfy REQ-CPP23-18-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-01-L01'> REQCPP231901L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib cassert shall satisfy REQ-CPP23-19-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-01-L02'> REQCPP231901L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib cerrno shall satisfy REQ-CPP23-19-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-01-L03'> REQCPP231901L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib stdexcept shall satisfy REQ-CPP23-19-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-01-L04'> REQCPP231901L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib system_error shall satisfy REQ-CPP23-19-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-01-L05'> REQCPP231901L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib stacktrace shall satisfy REQ-CPP23-19-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-02-L01'> REQCPP231902L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib stacktrace shall satisfy REQ-CPP23-19-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-02-L02'> REQCPP231902L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib system_error shall satisfy REQ-CPP23-19-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-19-02-L03'> REQCPP231902L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "19";
            normType = "shall";
        }
        doc /* stdlib stdexcept shall satisfy REQ-CPP23-19-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-01-L01'> REQCPP232001L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* stdlib memory shall satisfy REQ-CPP23-20-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-01-L02'> REQCPP232001L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* stdlib memory_resource shall satisfy REQ-CPP23-20-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-01-L03'> REQCPP232001L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* stdlib scoped_allocator shall satisfy REQ-CPP23-20-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-01-L04'> REQCPP232001L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* The allocator shall reserve storage without requiring a default constructor for the element type. */
    }

    requirement def <'REQ-CPP23-20-01-L05'> REQCPP232001L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[util.smartptr.shared.const]";
            normType = "shall";
        }
        doc /* Shared ownership shall release the managed object when control block allocation fails. */
    }

    requirement def <'REQ-CPP23-20-02-L01'> REQCPP232002L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* stdlib memory shall satisfy REQ-CPP23-20-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-02-L02'> REQCPP232002L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* stdlib memory_resource shall satisfy REQ-CPP23-20-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-02-L03'> REQCPP232002L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "20";
            normType = "shall";
        }
        doc /* stdlib scoped_allocator shall satisfy REQ-CPP23-20-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-20-02-L04'> REQCPP232002L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[util.smartptr.shared.create]";
            normType = "shall";
        }
        doc /* The shared object factory shall allocate aligned object storage and ownership state in one block. */
    }

    requirement def <'REQ-CPP23-21-02-L01'> REQCPP232102L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21";
            normType = "shall";
        }
        doc /* stdlib type_traits shall satisfy REQ-CPP23-21-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-21-02-L03'> REQCPP232102L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21";
            normType = "shall";
        }
        doc /* stdlib type_traits shall preserve identical lvalue references in the common reference type. */
    }

    requirement def <'REQ-CPP23-21-02-L02'> REQCPP232102L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21";
            normType = "shall";
        }
        doc /* stdlib ratio shall satisfy REQ-CPP23-21-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L01'> REQCPP2321301L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L02'> REQCPP2321301L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L03'> REQCPP2321301L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* ParserExpr.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L04'> REQCPP2321301L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L11'> REQCPP2321301L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* The compiler shall evaluate trivial copyability from eligible special members and subobjects independently of access to data members. */
    }

    requirement def <'REQ-CPP23-7-02-L20'> REQCPP23702L20 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.6.1.9";
            normType = "shall";
        }
        doc /* Static arithmetic casts shall invoke the selected conversion function of a class operand. */
    }

    requirement def <'REQ-CPP23-7-02-L21'> REQCPP23702L21 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.6.8";
            normType = "shall";
        }
        doc /* Floating-point three-way comparison shall distinguish less, equivalent, greater and unordered results. */
    }

    requirement def <'REQ-CPP23-21.3-01-L05'> REQCPP2321301L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L06'> REQCPP2321301L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L07'> REQCPP2321301L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L08'> REQCPP2321301L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L09'> REQCPP2321301L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-21.3-01-L10'> REQCPP2321301L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "21.3 / 15.2";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-21.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L01'> REQCPP232201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib utility shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L02'> REQCPP232201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib tuple shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L03'> REQCPP232201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib optional shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L04'> REQCPP232201L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib variant shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L05'> REQCPP232201L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib any shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L06'> REQCPP232201L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib expected shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L07'> REQCPP232201L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib bitset shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L08'> REQCPP232201L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib bit shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L09'> REQCPP232201L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib functional shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-01-L10'> REQCPP232201L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib typeindex shall satisfy REQ-CPP23-22-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L01'> REQCPP232202L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib charconv shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L02'> REQCPP232202L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib format shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L03'> REQCPP232202L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib expected shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L04'> REQCPP232202L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib optional shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L05'> REQCPP232202L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib variant shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L06'> REQCPP232202L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib any shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L07'> REQCPP232202L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib tuple shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L08'> REQCPP232202L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib utility shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-22-02-L09'> REQCPP232202L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "22";
            normType = "shall";
        }
        doc /* stdlib functional shall satisfy REQ-CPP23-22-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-01-L01'> REQCPP232301L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib string shall satisfy REQ-CPP23-23-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-01-L02'> REQCPP232301L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib string_view shall satisfy REQ-CPP23-23-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-01-L03'> REQCPP232301L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib cstring shall satisfy REQ-CPP23-23-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L01'> REQCPP232302L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib cctype shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L02'> REQCPP232302L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib cwctype shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L03'> REQCPP232302L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib cwchar shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L04'> REQCPP232302L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib cuchar shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L05'> REQCPP232302L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib string shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L06'> REQCPP232302L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib string_view shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-23-02-L07'> REQCPP232302L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23";
            normType = "shall";
        }
        doc /* stdlib cstring shall satisfy REQ-CPP23-23-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-01-L01'> REQCPP232401L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib array shall satisfy REQ-CPP23-24-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-01-L02'> REQCPP232401L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib vector shall satisfy REQ-CPP23-24-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-01-L03'> REQCPP232401L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib span shall satisfy REQ-CPP23-24-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-01-L04'> REQCPP232401L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib mdspan shall satisfy REQ-CPP23-24-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L01'> REQCPP232402L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib __detail/__from_range.hpp shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L02'> REQCPP232402L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib __detail/__rb_tree.hpp shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L03'> REQCPP232402L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib array shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L04'> REQCPP232402L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib vector shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L05'> REQCPP232402L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib deque shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L06'> REQCPP232402L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib forward_list shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L07'> REQCPP232402L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* List emplacement shall return an iterator that refers to the inserted element. */
    }

    requirement def <'REQ-CPP23-24-02-L08'> REQCPP232402L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib map shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L09'> REQCPP232402L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib set shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L10'> REQCPP232402L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib unordered_map shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L11'> REQCPP232402L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib unordered_set shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L12'> REQCPP232402L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib queue shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L13'> REQCPP232402L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib stack shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L14'> REQCPP232402L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib flat_map shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L15'> REQCPP232402L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib flat_set shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L16'> REQCPP232402L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib span shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-24-02-L17'> REQCPP232402L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "24";
            normType = "shall";
        }
        doc /* stdlib mdspan shall satisfy REQ-CPP23-24-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-26-02-L01'> REQCPP232602L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* stdlib iterator shall satisfy REQ-CPP23-26-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-26-02-L05'> REQCPP232602L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* stdlib iterator shall select iterator concepts from the explicit tag before the category tag. */
    }

    requirement def <'REQ-CPP23-26-02-L07'> REQCPP232602L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* Range access shall reject temporary ranges without borrowed iterators. */
    }

    requirement def <'REQ-CPP23-26-02-L06'> REQCPP232602L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* The iterator move function object shall mark its result as nodiscard. */
    }

    requirement def <'REQ-CPP23-26-02-L02'> REQCPP232602L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* stdlib ranges shall satisfy REQ-CPP23-26-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-26-02-L03'> REQCPP232602L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* stdlib coroutine shall satisfy REQ-CPP23-26-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-26-02-L04'> REQCPP232602L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "25 / 26";
            normType = "shall";
        }
        doc /* stdlib generator shall satisfy REQ-CPP23-26-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-01-L01'> REQCPP232701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-28";
            normType = "shall";
        }
        doc /* The predicate overload of equal shall require matching range lengths and a true result for every corresponding pair. */
    }

    requirement def <'REQ-CPP23-27-01-L05'> REQCPP232701L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-28";
            normType = "shall";
        }
        doc /* Sampling shall require a random access output iterator when the population iterator does not support forward traversal. */
    }

    requirement def <'REQ-CPP23-27-01-L02'> REQCPP232701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-28";
            normType = "shall";
        }
        doc /* stdlib numeric shall satisfy REQ-CPP23-27-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-01-L03'> REQCPP232701L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-28";
            normType = "shall";
        }
        doc /* stdlib cmath shall satisfy REQ-CPP23-27-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-01-L04'> REQCPP232701L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-28";
            normType = "shall";
        }
        doc /* stdlib cstdio shall satisfy REQ-CPP23-27-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L01'> REQCPP232702L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib execution shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L02'> REQCPP232702L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib algorithm shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L03'> REQCPP232702L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib numeric shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L04'> REQCPP232702L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib cmath shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L05'> REQCPP232702L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib cfenv shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L06'> REQCPP232702L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib complex shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L07'> REQCPP232702L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib numbers shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-27-02-L08'> REQCPP232702L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* Predefined random engines shall produce the specified reference sequences after default construction or integer seeding. */
    }

    requirement def <'REQ-CPP23-27-02-L09'> REQCPP232702L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27 / 28";
            normType = "shall";
        }
        doc /* stdlib valarray shall satisfy REQ-CPP23-27-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-29-01-L01'> REQCPP232901L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "29";
            normType = "shall";
        }
        doc /* backend_runtime.sysml shall satisfy REQ-CPP23-29-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-29-01-L02'> REQCPP232901L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "29";
            normType = "shall";
        }
        doc /* stdlib chrono shall satisfy REQ-CPP23-29-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-29-01-L03'> REQCPP232901L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "29";
            normType = "shall";
        }
        doc /* stdlib ctime shall satisfy REQ-CPP23-29-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-29-01-L04'> REQCPP232901L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "29";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-29-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-30-01-L01'> REQCPP233001L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "30";
            normType = "shall";
        }
        doc /* backend_runtime.sysml shall satisfy REQ-CPP23-30-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-30-01-L02'> REQCPP233001L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "30";
            normType = "shall";
        }
        doc /* stdlib clocale shall satisfy REQ-CPP23-30-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-30-01-L03'> REQCPP233001L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "30";
            normType = "shall";
        }
        doc /* stdlib locale shall satisfy REQ-CPP23-30-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-30-01-L04'> REQCPP233001L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "30";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-30-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-30-01-L05'> REQCPP233001L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[locale.cons]";
            normType = "shall";
        }
        doc /* A locale shall retain each installed facet until its last owner releases it. */
    }

    requirement def <'REQ-CPP23-31-01-L01'> REQCPP233101L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* backend_runtime.sysml shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L02'> REQCPP233101L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib cinttypes shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L03'> REQCPP233101L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib cstdio shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L04'> REQCPP233101L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib fstream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L05'> REQCPP233101L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib iomanip shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L06'> REQCPP233101L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib ios shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L07'> REQCPP233101L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib iosfwd shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L08'> REQCPP233101L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib iostream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L09'> REQCPP233101L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib istream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L10'> REQCPP233101L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib ostream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L11'> REQCPP233101L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib print shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L12'> REQCPP233101L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib spanstream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L13'> REQCPP233101L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib sstream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L14'> REQCPP233101L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib streambuf shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L15'> REQCPP233101L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib syncstream shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31-01-L16'> REQCPP233101L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.1 / 31.11";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-31-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31.12-01-L01'> REQCPP23311201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.12";
            normType = "shall";
        }
        doc /* backend_runtime.sysml shall satisfy REQ-CPP23-31.12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31.12-01-L02'> REQCPP23311201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.12";
            normType = "shall";
        }
        doc /* stdlib filesystem shall satisfy REQ-CPP23-31.12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-31.12-01-L03'> REQCPP23311201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "31.12";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-31.12-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-32-01-L01'> REQCPP233201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "32";
            normType = "shall";
        }
        doc /* backend_runtime.sysml shall satisfy REQ-CPP23-32-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-32-01-L02'> REQCPP233201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "32";
            normType = "shall";
        }
        doc /* stdlib regex shall satisfy REQ-CPP23-32-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-32-01-L03'> REQCPP233201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "32";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-32-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L01'> REQCPP233301L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* backend_runtime.sysml shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L02'> REQCPP233301L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* cxxabi_runtime.cpp shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L03'> REQCPP233301L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib atomic shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L04'> REQCPP233301L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib barrier shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L05'> REQCPP233301L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib condition_variable shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L06'> REQCPP233301L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* The futures library shall preserve reference identity and transfer packaged task ownership with its shared state. */
    }

    requirement def <'REQ-CPP23-33-01-L07'> REQCPP233301L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib latch shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L08'> REQCPP233301L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib mutex shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L09'> REQCPP233301L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib semaphore shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L10'> REQCPP233301L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib shared_mutex shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L11'> REQCPP233301L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib stop_token shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-33-01-L12'> REQCPP233301L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* The thread entry function shall invoke the stored callable with the stored arguments as rvalues. */
    }

    requirement def <'REQ-CPP23-33-01-L13'> REQCPP233301L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "33";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-33-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L01'> REQCPP234101L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Diagnostics.hpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L02'> REQCPP234101L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Diagnostics.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L03'> REQCPP234101L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L04'> REQCPP234101L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L05'> REQCPP234101L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* main.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L06'> REQCPP234101L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L07'> REQCPP234101L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L08'> REQCPP234101L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L09'> REQCPP234101L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L10'> REQCPP234101L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L11'> REQCPP234101L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-01-L12'> REQCPP234101L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-4.1-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-02-L01'> REQCPP234102L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-CPP23-4.1-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-02-L02'> REQCPP234102L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-4.1-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-03-L01'> REQCPP234103L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1 / 15.3";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-CPP23-4.1-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-03-L02'> REQCPP234103L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1 / 15.3";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-4.1-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-03-L03'> REQCPP234103L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1 / 15.3";
            normType = "shall";
        }
        doc /* main.cpp shall satisfy REQ-CPP23-4.1-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-04-L01'> REQCPP234104L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-4.1-04 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-04-L02'> REQCPP234104L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-4.1-04 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-04-L03'> REQCPP234104L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-4.1-04 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.1-04-L04'> REQCPP234104L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-4.1-04 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.6-01-L01'> REQCPP234601L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-4.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.6-01-L02'> REQCPP234601L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-4.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.6-01-L03'> REQCPP234601L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-4.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.6-01-L04'> REQCPP234601L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-4.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.6-01-L05'> REQCPP234601L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* SSA.cpp shall satisfy REQ-CPP23-4.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.6-01-L06'> REQCPP234601L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.6";
            normType = "shall";
        }
        doc /* SSAOptimizer.cpp shall satisfy REQ-CPP23-4.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.7-01-L01'> REQCPP234701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall satisfy REQ-CPP23-4.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.7-01-L02'> REQCPP234701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7";
            normType = "shall";
        }
        doc /* X64Encoder.cpp shall satisfy REQ-CPP23-4.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-4.7-01-L03'> REQCPP234701L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall satisfy REQ-CPP23-4.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-01-L01'> REQCPP23501L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5";
            normType = "shall";
        }
        doc /* Token.hpp shall satisfy REQ-CPP23-5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-01-L02'> REQCPP23501L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5";
            normType = "shall";
        }
        doc /* Lexer.hpp slice 2 shall satisfy REQ-CPP23-5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-01-L03'> REQCPP23501L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5";
            normType = "shall";
        }
        doc /* Lexer.hpp slice 3 shall satisfy REQ-CPP23-5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-01-L04'> REQCPP23501L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5";
            normType = "shall";
        }
        doc /* Lexer.cpp shall satisfy REQ-CPP23-5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-02-L01'> REQCPP23502L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /* Token.hpp shall satisfy REQ-CPP23-5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-02-L02'> REQCPP23502L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /* Lexer.hpp shall satisfy REQ-CPP23-5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-02-L03'> REQCPP23502L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /* Lexer.cpp shall satisfy REQ-CPP23-5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-02-L04'> REQCPP23502L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-02-L05'> REQCPP23502L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5.3 / 5.13";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-03-L01'> REQCPP23503L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5 / 15";
            normType = "shall";
        }
        doc /* Lexer.cpp shall satisfy REQ-CPP23-5-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-5-03-L02'> REQCPP23503L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "5 / 15";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-5-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-6-03-L01'> REQCPP23603L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph.hpp shall satisfy REQ-CPP23-6-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-6-03-L02'> REQCPP23603L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaLookup.cpp shall satisfy REQ-CPP23-6-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-6-03-L03'> REQCPP23603L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-6-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L01'> REQCPP236301L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L02'> REQCPP236301L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L03'> REQCPP236301L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L04'> REQCPP236301L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L05'> REQCPP236301L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* SemaLookup.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L06'> REQCPP236301L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L07'> REQCPP236301L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L08'> REQCPP236301L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.3-01-L09'> REQCPP236301L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.3 / 6.4";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-6.3-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-01-L01'> REQCPP236501L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph.hpp slice 1 shall satisfy REQ-CPP23-6.5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-01-L02'> REQCPP236501L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph.hpp slice 2 shall satisfy REQ-CPP23-6.5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-01-L03'> REQCPP236501L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph.hpp slice 3 shall satisfy REQ-CPP23-6.5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-01-L04'> REQCPP236501L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaLookup.cpp shall satisfy REQ-CPP23-6.5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-01-L05'> REQCPP236501L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-6.5-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L01'> REQCPP236502L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Type.hpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L02'> REQCPP236502L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L03'> REQCPP236502L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L13'> REQCPP236502L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Friend definitions shall search the enclosing class for type aliases. */
    }

    requirement def <'REQ-CPP23-6.5-02-L04'> REQCPP236502L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph.hpp slice 4 shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L05'> REQCPP236502L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* ScopeGraph.hpp slice 5 shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L06'> REQCPP236502L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L07'> REQCPP236502L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L08'> REQCPP236502L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L09'> REQCPP236502L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaLookup.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L10'> REQCPP236502L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* Unqualified namespace calls shall exclude unrelated class member templates from the candidate set. */
    }

    requirement def <'REQ-CPP23-6.5-02-L11'> REQCPP236502L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.5-02-L12'> REQCPP236502L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-6.5-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L01'> REQCPP236601L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L02'> REQCPP236601L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L03'> REQCPP236601L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L04'> REQCPP236601L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L05'> REQCPP236601L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L06'> REQCPP236601L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L07'> REQCPP236601L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.6-01-L08'> REQCPP236601L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.6 / 6.7 / 6.9";
            normType = "shall";
        }
        doc /* cxxabi_runtime.cpp shall satisfy REQ-CPP23-6.6-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L01'> REQCPP236801L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* Type.hpp slice 1 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L02'> REQCPP236801L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* Type.hpp slice 2 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L03'> REQCPP236801L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* Type.hpp slice 3 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L04'> REQCPP236801L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* Type.hpp slice 4 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L05'> REQCPP236801L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 5 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L06'> REQCPP236801L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 6 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L07'> REQCPP236801L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 7 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L08'> REQCPP236801L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 8 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L09'> REQCPP236801L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 9 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L10'> REQCPP236801L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 10 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L11'> REQCPP236801L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.hpp slice 11 shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.8-01-L12'> REQCPP236801L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.8";
            normType = "shall";
        }
        doc /* TypeSystem.cpp shall satisfy REQ-CPP23-6.8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L01'> REQCPP23693201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L02'> REQCPP23693201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* Type.hpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L03'> REQCPP23693201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L04'> REQCPP23693201L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L05'> REQCPP23693201L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L06'> REQCPP23693201L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L07'> REQCPP23693201L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L08'> REQCPP23693201L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.9.3.2 / 9.4.2";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-6.9.3.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-6.9.3.2-01-L09'> REQCPP23693201L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[basic.start.dynamic]";
            normType = "shall";
        }
        doc /* Dynamic initialisation of a global reference shall retain the address of the bound object. */
    }

    requirement def <'REQ-CPP23-7-01-L01'> REQCPP23701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 1 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L29'> REQCPP23701L29 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[basic.lookup]";
            normType = "shall";
        }
        doc /* Declared integer aliases shall take precedence over fallback extension spellings. */
    }

    requirement def <'REQ-CPP23-7-01-L02'> REQCPP23701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 2 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L03'> REQCPP23701L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 3 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L04'> REQCPP23701L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 4 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L05'> REQCPP23701L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 5 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L06'> REQCPP23701L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 6 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L07'> REQCPP23701L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 7 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L08'> REQCPP23701L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 8 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L09'> REQCPP23701L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 9 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L10'> REQCPP23701L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 10 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L11'> REQCPP23701L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 11 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L12'> REQCPP23701L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 12 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L13'> REQCPP23701L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 13 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L14'> REQCPP23701L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.hpp slice 14 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L15'> REQCPP23701L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* AST.cpp shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L16'> REQCPP23701L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 16 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L17'> REQCPP23701L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 17 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L18'> REQCPP23701L18 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 18 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L19'> REQCPP23701L19 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 19 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L20'> REQCPP23701L20 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 20 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L21'> REQCPP23701L21 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 21 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L22'> REQCPP23701L22 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 22 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L23'> REQCPP23701L23 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 23 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L24'> REQCPP23701L24 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 24 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L25'> REQCPP23701L25 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 25 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L26'> REQCPP23701L26 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp slice 26 shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L27'> REQCPP23701L27 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-01-L28'> REQCPP23701L28 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* ParserInternal.hpp shall satisfy REQ-CPP23-7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L01'> REQCPP23702L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* ASTStmt.hpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L02'> REQCPP23702L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L03'> REQCPP23702L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L04'> REQCPP23702L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* ASTVerifier.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L05'> REQCPP23702L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L17'> REQCPP23702L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Assignment requirements shall accept only modifiable lvalues for built-in assignment. */
    }

    requirement def <'REQ-CPP23-7-02-L16'> REQCPP23702L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Expression analysis shall deduce placeholder return types for overloaded subscript operators. */
    }

    requirement def <'REQ-CPP23-7-02-L19'> REQCPP23702L19 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Local aliases shall diagnose invalid decltype operands outside substitution contexts. */
    }

    requirement def <'REQ-CPP23-7-02-L18'> REQCPP23702L18 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* New expressions shall reject deleted constructors during scalar and array substitution. */
    }

    requirement def <'REQ-CPP23-7-02-L15'> REQCPP23702L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* Expression analysis shall deduce placeholder return types for overloaded dereference operators. */
    }

    requirement def <'REQ-CPP23-7-02-L06'> REQCPP23702L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L07'> REQCPP23702L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L08'> REQCPP23702L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L09'> REQCPP23702L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L10'> REQCPP23702L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L11'> REQCPP23702L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L12'> REQCPP23702L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* The compiler shall convert arithmetic values for floating-point reference binding and binary expressions. */
    }

    requirement def <'REQ-CPP23-7-02-L13'> REQCPP23702L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-02-L14'> REQCPP23702L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7-9";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L01'> REQCPP23703L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L02'> REQCPP23703L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* ParserInternal.hpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L03'> REQCPP23703L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* ParserExpr.cpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L04'> REQCPP23703L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* ParserStmt.cpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L05'> REQCPP23703L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* ParserInit.cpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L06'> REQCPP23703L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* ASTExpr.hpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7-03-L07'> REQCPP23703L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L01'> REQCPP237201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L02'> REQCPP237201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L03'> REQCPP237201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L04'> REQCPP237201L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L05'> REQCPP237201L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L06'> REQCPP237201L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L07'> REQCPP237201L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L08'> REQCPP237201L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L09'> REQCPP237201L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* SSA.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L10'> REQCPP237201L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.2 / 7.5 / 7.6";
            normType = "shall";
        }
        doc /* cxxabi_runtime.cpp shall satisfy REQ-CPP23-7.2-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.2-01-L11'> REQCPP237201L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.5.5.2 / 6.5.2";
            normType = "shall";
        }
        doc /* Lambda lookup shall search base classes of the captured object for unqualified member function calls. */
    }

    requirement def <'REQ-CPP23-13.8-01-L05'> REQCPP2313801L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 9.9";
            normType = "shall";
        }
        doc /* Type lookup shall resolve nested types from using-declarations against the instantiated base class. */
    }

    requirement def <'REQ-CPP23-13.8-01-L06'> REQCPP2313801L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8 / 9.9";
            normType = "shall";
        }
        doc /* Nested classes shall bind their base types to the enclosing template specialisation. */
    }

    requirement def <'REQ-CPP23-7.2-01-L12'> REQCPP237201L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.5.5.2 / 11.8.5";
            normType = "shall";
        }
        doc /* Explicit and implicit lambda calls through captured this shall respect the enclosing class access rights for inherited methods. */
    }

    requirement def <'REQ-CPP23-7.2-01-L13'> REQCPP237201L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[dcl.align]";
            normType = "shall";
        }
        doc /* Semantic analysis shall evaluate constant integer alignment operands before class layout. */
    }

    requirement def <'REQ-CPP23-7.2-01-L14'> REQCPP237201L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[expr.delete]";
            normType = "shall";
        }
        doc /* Array allocation and deallocation shall agree on the storage offset for element destruction. */
    }

    requirement def <'REQ-CPP23-7.2-01-L15'> REQCPP237201L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[new.delete]";
            normType = "shall";
        }
        doc /* The runtime shall honour replacement storage operators for scalar and array allocation and deallocation. */
    }

    requirement def <'REQ-CPP23-7.7-01-L01'> REQCPP237701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* ConstEval.hpp slice 1 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L02'> REQCPP237701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* ConstEval.hpp slice 2 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L03'> REQCPP237701L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* ConstEval.hpp slice 3 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L04'> REQCPP237701L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp slice 4 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L05'> REQCPP237701L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp slice 5 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L11'> REQCPP237701L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* Constant evaluation shall convert functional cast operands to the resolved scalar type. */
    }

    requirement def <'REQ-CPP23-7.7-01-L06'> REQCPP237701L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp slice 6 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L07'> REQCPP237701L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp slice 7 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L08'> REQCPP237701L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp slice 8 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L09'> REQCPP237701L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp slice 9 shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-01-L10'> REQCPP237701L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-7.7-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-02-L01'> REQCPP237702L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* ConstEval.hpp shall satisfy REQ-CPP23-7.7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-02-L02'> REQCPP237702L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* Constant evaluation shall invoke the selected converting constructor for initialisation from another class. */
    }

    requirement def <'REQ-CPP23-7.7-02-L03'> REQCPP237702L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-7.7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-02-L04'> REQCPP237702L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-7.7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-02-L05'> REQCPP237702L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-7.7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-02-L06'> REQCPP237702L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-7.7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-02-L07'> REQCPP237702L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* stdlib type_traits shall satisfy REQ-CPP23-7.7-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L01'> REQCPP237703L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* ConstEval.hpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L02'> REQCPP237703L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* SemaConstEval.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L03'> REQCPP237703L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L04'> REQCPP237703L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L05'> REQCPP237703L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* ParserExpr.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L06'> REQCPP237703L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* ParserStmt.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L07'> REQCPP237703L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* Lexer.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L08'> REQCPP237703L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* Preprocessor.cpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-7.7-03-L09'> REQCPP237703L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7 / 6.9.3.2";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-7.7-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L01'> REQCPP23801L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L02'> REQCPP23801L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L03'> REQCPP23801L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L04'> REQCPP23801L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* Sema.hpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L05'> REQCPP23801L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L06'> REQCPP23801L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L07'> REQCPP23801L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L08'> REQCPP23801L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L09'> REQCPP23801L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L10'> REQCPP23801L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L11'> REQCPP23801L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-8-01-L12'> REQCPP23801L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "8";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-8-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L01'> REQCPP23901L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L02'> REQCPP23901L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L03'> REQCPP23901L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Parser.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L04'> REQCPP23901L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L13'> REQCPP23901L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Placeholder deduction shall preserve the reference category of decltype(auto) operator results. */
    }

    requirement def <'REQ-CPP23-9-01-L14'> REQCPP23901L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Direct initialisation shall retain integral constants for local template arguments. */
    }

    requirement def <'REQ-CPP23-9-01-L15'> REQCPP23901L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Class template arguments shall resolve local integral constants without confusing scoped enumerators with type names. */
    }

    requirement def <'REQ-CPP23-9-01-L05'> REQCPP23901L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* SemaClass.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L06'> REQCPP23901L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L07'> REQCPP23901L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L08'> REQCPP23901L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L09'> REQCPP23901L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L10'> REQCPP23901L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L11'> REQCPP23901L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-01-L12'> REQCPP23901L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-9-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-03-L01'> REQCPP23903L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Diagnostics.hpp shall satisfy REQ-CPP23-9-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-03-L02'> REQCPP23903L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Diagnostics.cpp shall satisfy REQ-CPP23-9-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-9-03-L03'> REQCPP23903L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* The parser shall preserve constant evaluation specifiers before or after a declaration type. */
    }

    requirement def <'REQ-CPP23-9-03-L04'> REQCPP23903L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9";
            normType = "shall";
        }
        doc /* Parser.hpp shall satisfy REQ-CPP23-9-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-01-L01'> REQCPP2395401L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRDecl.cpp shall satisfy REQ-CPP23-9.5.4-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-01-L02'> REQCPP2395401L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-9.5.4-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-01-L03'> REQCPP2395401L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-9.5.4-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-01-L04'> REQCPP2395401L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-9.5.4-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-01-L05'> REQCPP2395401L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall satisfy REQ-CPP23-9.5.4-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L01'> REQCPP2395402L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* AST.hpp shall satisfy REQ-CPP23-9.5.4-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L02'> REQCPP2395402L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* Sema.cpp shall satisfy REQ-CPP23-9.5.4-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L03'> REQCPP2395402L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* The compiler shall provide separate return storage for large initial awaiters. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L04'> REQCPP2395402L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRExpr.cpp shall satisfy REQ-CPP23-9.5.4-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L05'> REQCPP2395402L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRStmt.cpp shall satisfy REQ-CPP23-9.5.4-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L06'> REQCPP2395402L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.5.4";
            normType = "shall";
        }
        doc /* HIRClassABI.cpp shall satisfy REQ-CPP23-9.5.4-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L07'> REQCPP2395402L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[over.oper]";
            normType = "shall";
        }
        doc /* The parser shall recognise operator co_await as an operator function name. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L08'> REQCPP2395402L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[expr.await]";
            normType = "shall";
        }
        doc /* Semantic analysis shall use the deduced return type of the selected promise await_transform overload. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L09'> REQCPP2395402L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[dcl.fct.def.coroutine]";
            normType = "shall";
        }
        doc /* The compiler shall copy coroutine parameters into the frame before promise construction. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L10'> REQCPP2395402L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[expr.await]";
            normType = "shall";
        }
        doc /* The compiler shall preserve resumed values in conditions, loop increments and assignments. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L11'> REQCPP2395402L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[dcl.fct.def.coroutine]";
            normType = "shall";
        }
        doc /* The compiler shall retain local object state across coroutine suspension. */
    }

    requirement def <'REQ-CPP23-9.5.4-02-L12'> REQCPP2395402L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "[over.oper]";
            normType = "shall";
        }
        doc /* The compiler shall encode operator co_await with the Itanium ABI operator code aw. */
    }

    requirement def <'REQ-CPP23-D-01-L01'> REQCPP23D01L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdarg.h shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L02'> REQCPP23D01L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stddef.h shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L03'> REQCPP23D01L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdint.h shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L04'> REQCPP23D01L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__addressof.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L05'> REQCPP23D01L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__char_traits.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L06'> REQCPP23D01L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__compressed_pair.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L07'> REQCPP23D01L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__config.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L08'> REQCPP23D01L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__string_fwd.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L09'> REQCPP23D01L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__swap.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-01-L10'> REQCPP23D01L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib __detail/__type_traits_core.hpp shall satisfy REQ-CPP23-D-01 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L01'> REQCPP23D02L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib assert.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L02'> REQCPP23D02L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib ctype.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L03'> REQCPP23D02L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib errno.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L04'> REQCPP23D02L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib fenv.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L05'> REQCPP23D02L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib float.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L06'> REQCPP23D02L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib inttypes.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L07'> REQCPP23D02L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib limits.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L08'> REQCPP23D02L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib locale.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L09'> REQCPP23D02L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib math.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L10'> REQCPP23D02L10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib setjmp.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L11'> REQCPP23D02L11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib signal.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L12'> REQCPP23D02L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdarg.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L13'> REQCPP23D02L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdbool.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L14'> REQCPP23D02L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stddef.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L15'> REQCPP23D02L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdint.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L16'> REQCPP23D02L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdio.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L17'> REQCPP23D02L17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib stdlib.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L18'> REQCPP23D02L18 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib string.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L19'> REQCPP23D02L19 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib strstream shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L20'> REQCPP23D02L20 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib tgmath.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L21'> REQCPP23D02L21 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib time.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L22'> REQCPP23D02L22 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib uchar.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L23'> REQCPP23D02L23 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib wchar.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-D-02-L24'> REQCPP23D02L24 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "Annex D";
            normType = "shall";
        }
        doc /* stdlib wctype.h shall satisfy REQ-CPP23-D-02 contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L01'> REQCPP23STDLIB17AL01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib version shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L11'> REQCPP23STDLIB17AL11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[meta.unary.cat]";
            normType = "shall";
        }
        doc /* Type traits shall classify extended integer aliases as integral types with mutually exclusive class and integer categories. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L02'> REQCPP23STDLIB17AL02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib __detail/__allocator_arg.hpp shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L03'> REQCPP23STDLIB17AL03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib __detail/__type_traits_core.hpp shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L04'> REQCPP23STDLIB17AL04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib type_traits shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L05'> REQCPP23STDLIB17AL05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib utility shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L06'> REQCPP23STDLIB17AL06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib memory shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L07'> REQCPP23STDLIB17AL07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib functional shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L08'> REQCPP23STDLIB17AL08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib tuple shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L09'> REQCPP23STDLIB17AL09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib expected shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17A-L10'> REQCPP23STDLIB17AL10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "16-22";
            normType = "shall";
        }
        doc /* stdlib cstdlib shall satisfy REQ-CPP23-STDLIB-17A contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L01'> REQCPP23STDLIB17BL01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* stdlib string shall satisfy REQ-CPP23-STDLIB-17B contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L02'> REQCPP23STDLIB17BL02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* stdlib string_view shall satisfy REQ-CPP23-STDLIB-17B contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L03'> REQCPP23STDLIB17BL03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* stdlib iterator shall satisfy REQ-CPP23-STDLIB-17B contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L07'> REQCPP23STDLIB17BL07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[range.prim.size]";
            normType = "shall";
        }
        doc /* Array size overloads shall return the declared extent during range constraint checks. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L04'> REQCPP23STDLIB17BL04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* stdlib ranges shall satisfy REQ-CPP23-STDLIB-17B contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L05'> REQCPP23STDLIB17BL05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* stdlib algorithm shall satisfy REQ-CPP23-STDLIB-17B contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17B-L06'> REQCPP23STDLIB17BL06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "23-26";
            normType = "shall";
        }
        doc /* stdlib numeric shall satisfy REQ-CPP23-STDLIB-17B contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L01'> REQCPP23STDLIB17CL01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib cmath shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L32'> REQCPP23STDLIB17CL32 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.eng.sub]";
            normType = "shall";
        }
        doc /* Subtract-with-carry engines shall accept extended unsigned words and retain their configured bit width. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L33'> REQCPP23STDLIB17CL33 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[locale.cons]";
            normType = "shall";
        }
        doc /* The locale constructor shall reject invalid locale names with a runtime error. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L31'> REQCPP23STDLIB17CL31 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist.uni.int]";
            normType = "shall";
        }
        doc /* Uniform sampling shall retain both words of extended integer bounds and samples. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L02'> REQCPP23STDLIB17CL02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* Distribution constructors shall preserve explicit parameters and support implicit default construction with the specified defaults. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L30'> REQCPP23STDLIB17CL30 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.dist]";
            normType = "shall";
        }
        doc /* Distribution streams shall retain normalised weights and interval boundaries. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L29'> REQCPP23STDLIB17CL29 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.eng.lcong]";
            normType = "shall";
        }
        doc /* Congruential transitions shall preserve the full remainder when the product exceeds the result width. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L28'> REQCPP23STDLIB17CL28 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.dist]";
            normType = "shall";
        }
        doc /* Weighted distributions shall evaluate callable weights at the specified sample positions. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L27'> REQCPP23STDLIB17CL27 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.adapt]";
            normType = "shall";
        }
        doc /* Adaptors shall reset their counters and tables after sequence initialisation. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L26'> REQCPP23STDLIB17CL26 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.seedseq]";
            normType = "shall";
        }
        doc /* Engines shall assemble seed sequence words in increasing order of significance. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L25'> REQCPP23STDLIB17CL25 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.eng]";
            normType = "shall";
        }
        doc /* Engine streams shall preserve the sequence of future values after partial cycles. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L03'> REQCPP23STDLIB17CL03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib valarray shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L04'> REQCPP23STDLIB17CL04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib chrono shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L05'> REQCPP23STDLIB17CL05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib locale shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L06'> REQCPP23STDLIB17CL06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib iomanip shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L07'> REQCPP23STDLIB17CL07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib sstream shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L08'> REQCPP23STDLIB17CL08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib filesystem shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L09'> REQCPP23STDLIB17CL09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib regex shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L10'> REQCPP23STDLIB17CL10 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "27-33";
            normType = "shall";
        }
        doc /* stdlib atomic shall satisfy REQ-CPP23-STDLIB-17C contract requirements. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L11'> REQCPP23STDLIB17CL11 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist]";
            normType = "shall";
        }
        doc /* Distribution observers shall return the specified support bounds and active parameter values. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L12'> REQCPP23STDLIB17CL12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist]";
            normType = "shall";
        }
        doc /* Scalar distributions shall sample their specified laws using the supplied engine and parameter values. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L13'> REQCPP23STDLIB17CL13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist.uni]";
            normType = "shall";
        }
        doc /* Uniform samplers shall exclude the real upper endpoint and reject biased integer samples. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L14'> REQCPP23STDLIB17CL14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.dist]";
            normType = "shall";
        }
        doc /* Scalar distributions shall preserve parameters across stream round trips. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L15'> REQCPP23STDLIB17CL15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.eng.mers]";
            normType = "shall";
        }
        doc /* Mersenne Twister specialisations shall expose the specified state dimensions and tempering constants. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L16'> REQCPP23STDLIB17CL16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.eng.mers]";
            normType = "shall";
        }
        doc /* Mersenne Twister specialisations shall expose their specified masks and initialisation multiplier. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L17'> REQCPP23STDLIB17CL17 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.util.canonical]";
            normType = "shall";
        }
        doc /* Canonical generation shall combine engine draws in ascending radix order and return a fraction below one. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L18'> REQCPP23STDLIB17CL18 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist.samp.discrete]";
            normType = "shall";
        }
        doc /* Discrete distributions shall normalise supplied weights and sample indices according to their probabilities. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L19'> REQCPP23STDLIB17CL19 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist.samp.pconst]";
            normType = "shall";
        }
        doc /* Piecewise constant distributions shall normalise interval weights and sample uniformly within each selected interval. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L20'> REQCPP23STDLIB17CL20 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.dist.samp.plinear]";
            normType = "shall";
        }
        doc /* Piecewise linear distributions shall integrate adjacent endpoint densities and sample the resulting linear segments. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L21'> REQCPP23STDLIB17CL21 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.dist]";
            normType = "shall";
        }
        doc /* Weighted distributions shall preserve their intervals and normalised weights during parameter copies. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L22'> REQCPP23STDLIB17CL22 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.util.seedseq]";
            normType = "shall";
        }
        doc /* Seed sequences shall mix all supplied seed words into the requested output range modulo two to the power of 32. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L23'> REQCPP23STDLIB17CL23 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.adapt.ibits]";
            normType = "shall";
        }
        doc /* Independent bit engines shall concatenate unbiased blocks of the specified widths from successive base engine draws. */
    }

    requirement def <'REQ-CPP23-STDLIB-17C-L24'> REQCPP23STDLIB17CL24 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Library";
            clause = "[rand.req.urng]";
            normType = "shall";
        }
        doc /* Uniform bit generators shall return unsigned integers and expose matching constant bounds in increasing order. */
    }

    requirement def <'REQ-ELF-1.2-01-L01'> REQELF1201L01 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "1.2 / 4.4";
            normType = "shall";
        }
        doc /* ELF64Writer.hpp shall satisfy REQ-ELF-1.2-01 contract requirements. */
    }

    requirement def <'REQ-ELF-1.2-01-L02'> REQELF1201L02 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "1.2 / 4.4";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall satisfy REQ-ELF-1.2-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L01'> REQELF4301L01 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* TargetInfo.hpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L02'> REQELF4301L02 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* CompilerDriver.hpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L03'> REQELF4301L03 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* HIR.hpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L04'> REQELF4301L04 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* SSA.hpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L05'> REQELF4301L05 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L06'> REQELF4301L06 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* X64Encoder.hpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ELF-4.3-01-L07'> REQELF4301L07 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3 / 4.4";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall satisfy REQ-ELF-4.3-01 contract requirements. */
    }

    requirement def <'REQ-ITAN-2.5-01-L01'> REQITAN2501L01 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 5.1";
            normType = "shall";
        }
        doc /* ABIInfo.hpp slice 1 shall satisfy REQ-ITAN-2.5-01 contract requirements. */
    }

    requirement def <'REQ-ITAN-2.5-01-L02'> REQITAN2501L02 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 5.1";
            normType = "shall";
        }
        doc /* ABIInfo.hpp slice 2 shall satisfy REQ-ITAN-2.5-01 contract requirements. */
    }

    requirement def <'REQ-ITAN-2.5-01-L03'> REQITAN2501L03 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 5.1";
            normType = "shall";
        }
        doc /* ABIInfo.hpp slice 3 shall satisfy REQ-ITAN-2.5-01 contract requirements. */
    }

    requirement def <'REQ-ITAN-2.5-01-L04'> REQITAN2501L04 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 5.1";
            normType = "shall";
        }
        doc /* ABIInfo.cpp shall satisfy REQ-ITAN-2.5-01 contract requirements. */
    }

    requirement def <'REQ-SDM-2.2-01-L01'> REQSDM2201L01 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.2";
            normType = "shall";
        }
        doc /* X64Encoder.hpp slice 1 shall satisfy REQ-SDM-2.2-01 contract requirements. */
    }

    requirement def <'REQ-SDM-2.2-01-L02'> REQSDM2201L02 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.2";
            normType = "shall";
        }
        doc /* X64Encoder.hpp slice 2 shall satisfy REQ-SDM-2.2-01 contract requirements. */
    }

    requirement def <'REQ-SDM-2.2-01-L03'> REQSDM2201L03 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.2";
            normType = "shall";
        }
        doc /* X64Encoder.cpp shall satisfy REQ-SDM-2.2-01 contract requirements. */
    }

    requirement def <'REQ-SDM-2.2-02-L01'> REQSDM2202L01 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A / Vol. 1";
            clause = "2.2 / 8";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall satisfy REQ-SDM-2.2-02 contract requirements. */
    }

    requirement def <'REQ-SDM-2.2-02-L02'> REQSDM2202L02 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A / Vol. 1";
            clause = "2.2 / 8";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall satisfy REQ-SDM-2.2-02 contract requirements. */
    }

    requirement def <'REQ-SDM-2.2-02-L03'> REQSDM2202L03 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A / Vol. 1";
            clause = "2.2 / 8";
            normType = "shall";
        }
        doc /* X64Encoder.cpp shall satisfy REQ-SDM-2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.1.2-01-L01'> REQSYSV31201L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.1.2";
            normType = "shall";
        }
        doc /* TargetInfo.hpp shall satisfy REQ-SYSV-3.1.2-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.1.2-01-L02'> REQSYSV31201L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.1.2";
            normType = "shall";
        }
        doc /* TargetInfo.cpp shall satisfy REQ-SYSV-3.1.2-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-01-L01'> REQSYSV32201L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* TargetInfo.hpp shall satisfy REQ-SYSV-3.2.2-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-01-L02'> REQSYSV32201L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* TargetInfo.cpp shall satisfy REQ-SYSV-3.2.2-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L01'> REQSYSV32202L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp slice 1 shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L02'> REQSYSV32202L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp slice 2 shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L03'> REQSYSV32202L03 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp slice 3 shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L04'> REQSYSV32202L04 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp slice 4 shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L05'> REQSYSV32202L05 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp slice 5 shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L06'> REQSYSV32202L06 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L07'> REQSYSV32202L07 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* MIRVerifier.hpp shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.2-02-L08'> REQSYSV32202L08 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* MIRVerifier.cpp shall satisfy REQ-SYSV-3.2.2-02 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.3-01-L01'> REQSYSV32301L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.3";
            normType = "shall";
        }
        doc /* ABIInfo.hpp slice 1 shall satisfy REQ-SYSV-3.2.3-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.3-01-L02'> REQSYSV32301L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.3";
            normType = "shall";
        }
        doc /* ABIInfo.hpp slice 2 shall satisfy REQ-SYSV-3.2.3-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.2.3-01-L03'> REQSYSV32301L03 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.3";
            normType = "shall";
        }
        doc /* ABIInfo.cpp shall satisfy REQ-SYSV-3.2.3-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.5.1-01-L01'> REQSYSV35101L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.hpp slice 1 shall satisfy REQ-SYSV-3.5.1-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.5.1-01-L02'> REQSYSV35101L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.hpp slice 2 shall satisfy REQ-SYSV-3.5.1-01 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.5.1-01-L03'> REQSYSV35101L03 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.cpp shall satisfy REQ-SYSV-3.5.1-01 contract requirements. */
    }


    requirement def <'REQ-ABI-ITANIUM-03-L15'> REQABIITANIUM03L15 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 15 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L16'> REQABIITANIUM03L16 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 16 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-ABI-ITANIUM-03-L17'> REQABIITANIUM03L17 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "2.5 / 3.2";
            normType = "shall";
        }
        doc /* HIRInternal.hpp slice 17 shall satisfy REQ-ABI-ITANIUM-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L12'> REQCPP231303L12 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 12 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L13'> REQCPP231303L13 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 13 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L14'> REQCPP231303L14 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateInternal.hpp slice 14 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L15'> REQCPP231303L15 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateInternal.hpp slice 15 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-CPP23-13-03-L16'> REQCPP231303L16 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.7 / 13.10";
            normType = "shall";
        }
        doc /* SemaTemplateDeduct.cpp slice 16 shall satisfy REQ-CPP23-13-03 contract requirements. */
    }

    requirement def <'REQ-SYSV-3.5.1-02-L01'> REQSYSV35102L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.hpp shall declare boolean target fields controlling SSE, static guards, builtins, and global stack canaries. */
    }

    requirement def <'REQ-SYSV-3.5.1-02-L02'> REQSYSV35102L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.cpp shall initialise default SSE, static-guard, builtin, and global stack-protector flags across target profiles. */
    }

    requirement def <'REQ-ARCH-DRV-02-L01'> REQARCHDRV02L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "2";
            normType = "shall";
        }
        doc /* CompileOptions in CompilerDriver.hpp shall store kernel hardening flags and optional dependency output paths. */
    }

    requirement def <'REQ-ARCH-DRV-02-L02'> REQARCHDRV02L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "2";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall propagate kernel hardening flags to TargetInfo, locate sibling Victorios roots, and write dependency files. */
    }

    requirement def <'REQ-ARCH-DRV-02-L03'> REQARCHDRV02L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "2";
            normType = "shall";
        }
        doc /* The driver entry in main.cpp shall accept freestanding kernel flags, PIE flags, and dependency-generation options. */
    }

    requirement def <'REQ-CPP23-13.8-02-L01'> REQCPP2313802L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* SemaCoreAnalyse1.cpp shall defer struct-field concept checks until member and alias signatures register. */
    }

    requirement def <'REQ-CPP23-13.8-02-L02'> REQCPP2313802L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall resolve member signatures without caching provisional incomplete-pass constraint failures. */
    }

    requirement def <'REQ-CPP23-13.8-02-L05'> REQCPP2313802L05 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* SemaConcepts.cpp shall check simple and compound requirements in an unevaluated context. */
    }

    requirement def <'REQ-CPP23-13.8-02-L07'> REQCPP2313802L07 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* Expression requirements shall reject calls with undeduced result types. */
    }

    requirement def <'REQ-CPP23-13.8-02-L06'> REQCPP2313802L06 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* Concept constraints shall substitute dependent default type arguments using earlier bindings. */
    }

    requirement def <'REQ-CPP23-13.8-02-L09'> REQCPP2313802L09 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* Pack discovery shall inspect parameter types inside requires expressions. */
    }

    requirement def <'REQ-CPP23-13.8-02-L08'> REQCPP2313802L08 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* Template candidates shall expand folded requirements before constraint evaluation. */
    }

    requirement def <'REQ-CPP23-13.8-02-L03'> REQCPP2313802L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiateLookup.cpp shall bind default NTTP arguments when class templates specify empty angle brackets. */
    }

    requirement def <'REQ-CPP23-13.8-02-L04'> REQCPP2313802L04 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.5.3 / 13.8";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiate.cpp shall propagate enclosing class template NTTP values during member template instantiation. */
    }

    requirement def <'REQ-CPP23-9.4-01-L01'> REQCPP239401L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.6.1.5 / 9.4.5";
            normType = "shall";
        }
        doc /* ParserStmtVar.cpp shall deduce unsized array bounds from direct-list-initialiser brace element counts. */
    }

    requirement def <'REQ-CPP23-9.4-01-L02'> REQCPP239401L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.6.1.5 / 9.4.5";
            normType = "shall";
        }
        doc /* SemaCoreCall3.cpp shall determine arrow-call receiver constness from pointee qualification rather than top-level pointer constness. */
    }

    requirement def <'REQ-ITAN-3.3.2-01-L01'> REQITAN33201L01 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* HIRStmtStatic.cpp shall emit direct byte-flag static initialisation without __cxa_guard runtime calls when noThreadsafeStatics is active. */
    }

    requirement def <'REQ-ITAN-3.3.2-01-L02'> REQITAN33201L02 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* ABIInfo.hpp shall expose target threadsafe-static and builtin-suppression queries to HIR lowering units. */
    }

    requirement def <'REQ-CPP23-33.5-01-L01'> REQCPP2333501L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7 / 33.5";
            normType = "shall";
        }
        doc /* SemaCoreCall1.cpp shall type-check __atomic_add_fetch, __atomic_sub_fetch, __atomic_and_fetch, __atomic_or_fetch, and __atomic_xor_fetch calls. */
    }

    requirement def <'REQ-CPP23-33.5-01-L02'> REQCPP2333501L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.7 / 33.5";
            normType = "shall";
        }
        doc /* HIRExprBuiltins.cpp shall lower post-operation __atomic_*_fetch calls to atomic read-modify-write sequences returning the updated result. */
    }

    requirement def <'REQ-SYSV-3.2.2-03-L01'> REQSYSV32203L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall declare stack-protector frame metadata on X64Function descriptors. */
    }

    requirement def <'REQ-SYSV-3.2.2-03-L02'> REQSYSV32203L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall load global __stack_chk_guard canaries in prologues, verify them before returns, and trap via __stack_chk_fail. */
    }

    requirement def <'REQ-SDM-2.2-03-L01'> REQSDM2203L01 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 1";
            clause = "13.1";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall omit variadic XMM register saves and reject floating-point SSE lowering when disableSse is active. */
    }

    requirement def <'REQ-SDM-2.2-03-L02'> REQSDM2203L02 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 1";
            clause = "13.1";
            normType = "shall";
        }
        doc /* MIRVerifier.cpp shall reject any XMM operand or SSE mnemonic when TargetInfo::disableSse is active. */
    }

    requirement def <'REQ-CPP23-4.1-05-L01'> REQCPP234105L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriverPipeline.cpp shall lower freestanding kernel translation units through verified HIR, SSA, and MIR stages. */
    }

    requirement def <'REQ-CPP23-4.1-05-L02'> REQCPP234105L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall emit kernel-model relocatable ELF64 objects compatible with ld.lld higher-half kernel scripts. */
    }

    requirement def <'REQ-SYSV-3.5.1-03-L01'> REQSYSV35103L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.hpp shall declare the stackProtectorTlsGuard boolean field on TargetInfo descriptors. */
    }

    requirement def <'REQ-SYSV-3.5.1-03-L02'> REQSYSV35103L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.5.1";
            normType = "shall";
        }
        doc /* TargetInfo.cpp shall initialise stackProtectorTlsGuard to false across freestanding and hosted target profiles. */
    }

    requirement def <'REQ-ARCH-DRV-03-L01'> REQARCHDRV03L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "3";
            normType = "shall";
        }
        doc /* CompileOptions in CompilerDriver.hpp shall store explicit thread-local stack-protector guard selection flags. */
    }

    requirement def <'REQ-ARCH-DRV-03-L02'> REQARCHDRV03L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "3";
            normType = "shall";
        }
        doc /* CompilerDriver.cpp shall enable global stack-protector guards on freestanding targets unless thread-local guard mode is active. */
    }

    requirement def <'REQ-ARCH-DRV-03-L03'> REQARCHDRV03L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Driver";
            clause = "3";
            normType = "shall";
        }
        doc /* The driver entry in main.cpp shall accept -mstack-protector-guard=tls, -fpie, -fno-pie, and -fno-pic options. */
    }

    requirement def <'REQ-CPP23-9.12-01-L01'> REQCPP2391201L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.12";
            normType = "shall";
        }
        doc /* FunctionDecl in ASTDecl.hpp shall declare the noStackProtector boolean attribute flag. */
    }

    requirement def <'REQ-CPP23-9.12-01-L02'> REQCPP2391201L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.12";
            normType = "shall";
        }
        doc /* Parser.hpp shall declare pending no_stack_protector attribute state for function declaration parsing. */
    }

    requirement def <'REQ-CPP23-9.12-01-L03'> REQCPP2391201L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.12";
            normType = "shall";
        }
        doc /* ParserDeclAttr.cpp shall recognise GNU and standard no_stack_protector attributes during declaration attribute parsing. */
    }

    requirement def <'REQ-CPP23-13.8-03-L01'> REQCPP2313803L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiateHelpers.cpp shall classify concrete evaluated non-type template arguments as non-dependent during constrained class instantiation. */
    }

    requirement def <'REQ-CPP23-13.8-03-L02'> REQCPP2313803L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "13.8";
            normType = "shall";
        }
        doc /* SemaCoreType3.cpp shall refresh canonicalType to the instantiated record node when resolving concrete class template specialisations. */
    }

    requirement def <'REQ-ITAN-3.3.2-02-L01'> REQITAN33202L01 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* HIRStmtStatic.cpp shall emit weak COMDAT linkage for static local storage and guards declared inside weak functions. */
    }

    requirement def <'REQ-ITAN-3.3.2-02-L02'> REQITAN33202L02 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* HIRFunction in HIR.hpp shall declare the noStackProtector boolean attribute field. */
    }

    requirement def <'REQ-ITAN-3.3.2-02-L03'> REQITAN33202L03 {
        @NormativeRef {
            'standard' = "Itanium C++ ABI";
            volume = "Base";
            clause = "3.3.2";
            normType = "shall";
        }
        doc /* HIRDeclFunc.cpp shall propagate FunctionDecl::noStackProtector onto lowered HIRFunction descriptors. */
    }

    requirement def <'REQ-ARCH-SSA-02-L01'> REQARCHSSA02L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "2";
            normType = "shall";
        }
        doc /* SSAFunction in SSA.hpp shall declare the noStackProtector boolean attribute field. */
    }

    requirement def <'REQ-ARCH-SSA-02-L02'> REQARCHSSA02L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "2";
            normType = "shall";
        }
        doc /* SSA.cpp shall copy HIRFunction::noStackProtector onto lowered SSAFunction descriptors. */
    }

    requirement def <'REQ-ARCH-SSA-02-L03'> REQARCHSSA02L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "SSA";
            clause = "2";
            normType = "shall";
        }
        doc /* SSAOptimizerMem2RegInline.cpp shall reject inlining when caller and callee noStackProtector attributes differ. */
    }

    requirement def <'REQ-SYSV-3.2.2-04-L01'> REQSYSV32204L01 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall declare MovFromFsDisp and record noStackProtector metadata on X64Function descriptors. */
    }

    requirement def <'REQ-SYSV-3.2.2-04-L02'> REQSYSV32204L02 {
        @NormativeRef {
            'standard' = "System V AMD64 ABI";
            volume = "Base";
            clause = "3.2.2";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall suppress canaries when noStackProtector is true and emit thread-local %fs:0x28 canary checks when selected. */
    }

    requirement def <'REQ-SDM-2.2-04-L01'> REQSDM2204L01 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.1.5";
            normType = "shall";
        }
        doc /* X64EncoderInsts.cpp shall encode MovFromFsDisp with FS prefix 0x64, REX.W, SIB addressing, and 32-bit displacement. */
    }

    requirement def <'REQ-SDM-2.2-04-L02'> REQSDM2204L02 {
        @NormativeRef {
            'standard' = "Intel SDM";
            volume = "Vol. 2A";
            clause = "2.1.5";
            normType = "shall";
        }
        doc /* MIRVerifier.cpp shall reject stack canaries on noStackProtector functions and invalid MovFromFsDisp instructions. */
    }

    requirement def <'REQ-CPP23-4.1-06-L01'> REQCPP234106L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriverPipeline.cpp shall lower freestanding Ring-3 PIE server translation units through HIR, SSA, and MIR without diagnostics. */
    }

    requirement def <'REQ-CPP23-4.1-06-L02'> REQCPP234106L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall emit position-independent ELF64 relocatable objects compatible with ld.lld PIE linking for VictoriOS Ring-3 servers. */
    }

    requirement def <'REQ-CPP23-7.5-01-L01'> REQCPP237501L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.5";
            normType = "shall";
        }
        doc /* ParserExprPrimary.cpp shall parse __builtin_bit_cast(T, expr) as a primary expression node enabling direct postfix operations. */
    }

    requirement def <'REQ-CPP23-7.5-01-L02'> REQCPP237501L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.5";
            normType = "shall";
        }
        doc /* ParserExprUnary.cpp shall delegate __builtin_bit_cast expressions to primary-expression parsing without duplicating unary bit-cast handling. */
    }

    requirement def <'REQ-CPP23-9.7-01-L01'> REQCPP239701L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.7.1";
            normType = "shall";
        }
        doc /* ParserDeclEnumUsing.cpp shall parse enum : UnderlyingType declarations without requiring an enumeration identifier before the colon. */
    }

    requirement def <'REQ-CPP23-9.7-01-L02'> REQCPP239701L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "9.7.1";
            normType = "shall";
        }
        doc /* ParserTopLevel.cpp shall register unnamed fixed-underlying-type enumerations into the active namespace and translation unit. */
    }

    requirement def <'REQ-ARCH-VIS-01-L01'> REQARCHVIS01L01 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Lex";
            clause = "Visibility";
            normType = "shall";
        }
        doc /* PreprocessorDirectives.cpp shall preserve #pragma GCC visibility push and pop directives as deterministic marker tokens. */
    }

    requirement def <'REQ-ARCH-VIS-01-L02'> REQARCHVIS01L02 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parse";
            clause = "Visibility";
            normType = "shall";
        }
        doc /* ASTDecl.hpp shall record hidden symbol visibility metadata on FunctionDecl and VarDecl descriptors. */
    }

    requirement def <'REQ-ARCH-VIS-01-L03'> REQARCHVIS01L03 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parse";
            clause = "Visibility";
            normType = "shall";
        }
        doc /* Parser.hpp shall maintain a visibility scope stack updated by visibility pragma push and pop markers. */
    }

    requirement def <'REQ-ARCH-VIS-01-L04'> REQARCHVIS01L04 {
        @NormativeRef {
            'standard' = "CENTURION-ARCH";
            volume = "Parse";
            clause = "Visibility";
            normType = "shall";
        }
        doc /* ParserDeclAttr.cpp shall parse GNU visibility attributes for default and hidden symbol visibility on declarations. */
    }

    requirement def <'REQ-CPP23-6.5-03-L01'> REQCPP236503L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5 / 9.11";
            normType = "shall";
        }
        doc /* SemaCoreAnalyse1.cpp shall register using-namespace directives declared inside extern linkage blocks into the active lexical scope. */
    }

    requirement def <'REQ-CPP23-6.5-03-L02'> REQCPP236503L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5 / 9.11";
            normType = "shall";
        }
        doc /* SemaLookupNames.cpp shall search nominated namespaces from linkage-block using-directives during unqualified identifier and function lookup. */
    }

    requirement def <'REQ-CPP23-6.5-03-L03'> REQCPP236503L03 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "6.5 / 13.8";
            normType = "shall";
        }
        doc /* SemaTemplateInstantiateLookup.cpp shall resolve enclosing namespace constexpr variables used as non-type template arguments inside type aliases. */
    }

    requirement def <'REQ-CPP23-7.7-04-L01'> REQCPP237704L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEvalObject.cpp shall evaluate constexpr aggregate struct and array initialisers whose members store static function addresses. */
    }

    requirement def <'REQ-CPP23-7.7-04-L02'> REQCPP237704L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "7.7";
            normType = "shall";
        }
        doc /* SemaConstEvalBinary.cpp shall evaluate constexpr long double binary arithmetic expressions using deterministic floating-point precision. */
    }

    requirement def <'REQ-ELF-4.3-02-L01'> REQELF4302L01 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3";
            normType = "shall";
        }
        doc /* HIR.hpp shall declare isHiddenVisibility boolean metadata on HIRFunction and HIRGlobal descriptors. */
    }

    requirement def <'REQ-ELF-4.3-02-L02'> REQELF4302L02 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3";
            normType = "shall";
        }
        doc /* HIRDeclFunc.cpp shall copy AST hidden visibility flags onto lowered HIR function and global descriptors. */
    }

    requirement def <'REQ-ELF-4.3-02-L03'> REQELF4302L03 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3";
            normType = "shall";
        }
        doc /* SSA.hpp shall declare isHiddenVisibility boolean metadata on SSAFunction and SSAGlobal descriptors. */
    }

    requirement def <'REQ-ELF-4.3-02-L04'> REQELF4302L04 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.3";
            normType = "shall";
        }
        doc /* SSA.cpp shall preserve HIR hidden visibility flags onto lowered SSA function and global descriptors. */
    }

    requirement def <'REQ-ELF-4.4-01-L01'> REQELF4401L01 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.4";
            normType = "shall";
        }
        doc /* X64Machine.hpp shall record isHiddenVisibility metadata on X64Function and X64Global machine descriptors. */
    }

    requirement def <'REQ-ELF-4.4-01-L02'> REQELF4401L02 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.4";
            normType = "shall";
        }
        doc /* X64Machine.cpp shall emit GotPcRel loads for preemptible non-hidden globals under -fPIC while preserving PC32 for hidden symbols. */
    }

    requirement def <'REQ-ELF-4.4-01-L03'> REQELF4401L03 {
        @NormativeRef {
            'standard' = "ELF64";
            volume = "Base";
            clause = "4.4";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall encode STV_HIDDEN in Elf64_Sym st_other for hidden symbols and emit valid PIC relocations. */
    }

    requirement def <'REQ-CPP23-4.1-07-L01'> REQCPP234107L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriverPipeline.cpp shall lower all VictoriOS C++23 libc and loader units cleanly in static and -fPIC modes. */
    }

    requirement def <'REQ-CPP23-4.1-07-L02'> REQCPP234107L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall emit static and PIC ELF64 objects linking cleanly into libc.a, libm.a, libc.so, and ld-victorios.so. */
    }

    requirement def <'REQ-CPP23-4.1-08-L01'> REQCPP234108L01 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* CompilerDriverPipeline.cpp shall select VictoriOS static executable emission for x86_64-unknown-victorios targets without external link inputs. */
    }

    requirement def <'REQ-CPP23-4.1-08-L02'> REQCPP234108L02 {
        @NormativeRef {
            'standard' = "ISO/IEC 14882:2024";
            volume = "Core";
            clause = "4.1";
            normType = "shall";
        }
        doc /* ELF64Writer.cpp shall emit separate read-execute and read-write PT_LOAD segments with VictoriOS exit syscalls for static executables. */
    }
}
