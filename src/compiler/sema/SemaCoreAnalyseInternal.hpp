/**
 * @file SemaCoreAnalyseInternal.hpp
 * @brief Internal analysis helper declarations for split Sema translation-unit files.
 */
#pragma once

#include "SemaCoreInternal.hpp"

namespace compiler::sema {

/// @cond INTERNAL

namespace detail {

struct OdrState {
    std::unordered_set<const compiler::parse::FunctionDecl*> speculativeOdrUsed {};
    std::unordered_set<std::string> visitedDefaultCtorStructs {};
    std::unordered_set<const compiler::parse::FunctionDecl*> collectedOdrFuncs {};
    std::unordered_set<const compiler::parse::FunctionDecl*> skippedUnusableCtors {};
    std::unordered_set<const compiler::parse::FunctionDecl*> speculativeFunctions {};
    bool collectingSpeculative { false };
};

struct AnalyzeState {
    std::unordered_set<std::string> seenPrimaryStructTmpls {};
    std::unordered_set<std::string> seenPrimaryVarTmpls {};
    std::unordered_set<std::string> seenEnumDefs {};
    std::unordered_map<std::string, compiler::parse::StructDecl*> seenStructDefs {};
    std::unordered_map<std::string, compiler::parse::Type> seenAliasDefs {};
    std::vector<compiler::parse::TypeAliasDecl*> deferredTmplAliases {};
    std::unordered_set<const compiler::parse::Expr*> analyzedDefaultInits {};
    std::unordered_set<std::string> seenGlobalDefs {};
    std::unordered_set<std::string> externDeclaredGlobals {};
    OdrState odr {};
    bool hasGlobalConstError { false };
};

struct OdrWorkItem {
    const compiler::parse::Expr* expr { nullptr };
    const compiler::parse::Stmt* stmt { nullptr };
    std::string defaultCtorStruct {};
};

bool analyzeGlobalInitializer(
    Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces);
bool analyzeImpl(Sema& self, compiler::parse::TranslationUnit* tu);
bool checkAndRegisterGlobal(Sema& self, compiler::parse::GlobalVarDecl* gv, AnalyzeState& st);
bool checkGlobalAbstractStruct(const Sema& self, const compiler::parse::GlobalVarDecl* gv);
bool checkPartialSpecIdentity(Sema& self, const compiler::parse::TemplateDecl* tmpl);
bool checkStaticAssertsAndNoexcept(Sema& self);
void expandOdrExprBasic(OdrState& odr, const compiler::parse::Expr* expr, std::vector<OdrWorkItem>& work);
void expandOdrStruct(const Sema& self, OdrState& odr, const std::string& structName, std::vector<OdrWorkItem>& work);
std::vector<std::string> extractEnclosingNs(const std::string& qname);
const compiler::parse::StructDecl* findGlobalStructDecl(const Sema& self, const compiler::parse::GlobalVarDecl* gv);
bool isDependentTemplateNestedStruct(const Sema& self, const compiler::parse::StructDecl* sd);
bool isUninitializedGlobalRef(const compiler::parse::GlobalVarDecl* gv);
bool layoutAndCheckUsings(Sema& self);
void markFnOdrUsed(OdrState& odr, compiler::parse::FunctionDecl* fn);
void markSymbolOdrUsed(const Sema& self, OdrState& odr, const std::string& sym);
void preAnalyzeDefaultMemberInits(Sema& self, AnalyzeState& st, bool speculative);
void preRegisterConstexprGlobals(Sema& self);
bool processExplicitInstantiations(Sema& self);
void pushOdrExpr(std::vector<OdrWorkItem>& work, const compiler::parse::Expr* e);
void pushOdrStmt(std::vector<OdrWorkItem>& work, const compiler::parse::Stmt* s);
void pushOdrStruct(std::vector<OdrWorkItem>& work, const compiler::parse::Type& t);
void pushOdrStructName(std::vector<OdrWorkItem>& work, const std::string& name);
bool registerAliasesAndEnums(Sema& self, AnalyzeState& st);
bool registerAllFunctions(Sema& self);
/// @brief Collect concrete explicit function specialisations for normal overload registration.
/// @satisfies REQ-CPP23-13.7-01-L05
bool collectFunctionSpecialisations(Sema& self);
bool registerConceptsAndTemplates(Sema& self, AnalyzeState& st);
bool registerEnumsAndStructs(Sema& self, AnalyzeState& st);
void resetSemaState(Sema& self, compiler::parse::TranslationUnit* tu);
bool serializeFloatAPValue(
    const compiler::parse::Type& t, const APValue& val, std::vector<uint8_t>& buf, uint64_t offset);
void speculativeEvalConstexprGlobal(Sema& self, const compiler::parse::GlobalVarDecl* gv);
bool validateGlobalDeclHeader(
    Sema& self, compiler::parse::GlobalVarDecl* gv, const std::vector<std::string>& gvNamespaces);

} // namespace detail

/// @endcond

} // namespace compiler::sema
