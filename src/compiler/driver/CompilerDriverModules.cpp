/**
 * @file CompilerDriverModules.cpp
 * @brief C++20/23 module syntax stripping, BMI loading, graph resolution, and BMI1 emission.
 */
#include "CompilerDriverInternal.hpp"

#include "compiler/diag/SourceManager.hpp"
#include "compiler/hir/ABIInfo.hpp"
#include "compiler/lex/Lexer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

/// @cond INTERNAL
namespace compiler::driver {

namespace {

/**
 * @brief Options controlling module syntax stripping and BMI source extraction.
 */
struct StripModuleOptions {
    bool stopAtPrivateFragment { false };
    std::string* outDeclaredModule { nullptr };
    bool* outIsInterface { nullptr };
    std::vector<std::string>* outExportedImports { nullptr };
};

std::string trimWhitespace(std::string s)
{
    const size_t first = s.find_first_not_of(" \t\r");
    if (first == std::string::npos) {
        return "";
    }
    s = s.substr(first);
    while (!s.empty() && ((s.back() == ' ') || (s.back() == '\t') || (s.back() == '\r'))) {
        s.pop_back();
    }
    return s;
}

void recordModuleImport(std::string target, bool isExported, const std::string& activePrimaryModule,
    std::vector<std::string>& outImported, std::vector<std::string>* outExported)
{
    target = trimWhitespace(std::move(target));
    if (target.empty()) {
        return;
    }
    if ((target.front() == ':') && !activePrimaryModule.empty()) {
        target = activePrimaryModule + target;
    } else {
        const bool isHdr = (target.size() >= 2u)
            && (((target.front() == '"') && (target.back() == '"'))
                || ((target.front() == '<') && (target.back() == '>')));
        if (isHdr) {
            target = "__hdr__:" + target.substr(1u, target.size() - 2u);
        }
    }
    if (isExported && (outExported != nullptr)) {
        outExported->push_back(target);
    }
    outImported.push_back(std::move(target));
}

bool handleModuleDeclLine(const std::string& trimmed, std::string& activePrimaryModule,
    std::vector<std::string>& outImportedModules, const StripModuleOptions& opts)
{
    const bool isExp   = (trimmed.rfind("export module ", 0) == 0);
    const size_t start = isExp ? 14u : 7u;
    const size_t semi  = trimmed.find(';', start);
    const std::string m
        = trimWhitespace(semi != std::string::npos ? trimmed.substr(start, semi - start) : trimmed.substr(start));
    if (m.empty()) {
        return true;
    }
    const size_t colonPos = m.find(':');
    activePrimaryModule   = (colonPos == std::string::npos) ? m : m.substr(0u, colonPos);
    if (opts.outDeclaredModule != nullptr) {
        *opts.outDeclaredModule = m;
    }
    if (opts.outIsInterface != nullptr) {
        *opts.outIsInterface = isExp;
    }
    if (!isExp && (colonPos == std::string::npos)) {
        outImportedModules.push_back(m);
    }
    return true;
}

bool updateExportBlockState(const std::string& trimmed, bool& pendingExportBlock, int& exportBraceDepth)
{
    if ((trimmed == "export {") || (trimmed == "export{")) {
        pendingExportBlock = true;
        exportBraceDepth   = 1;
        return true;
    }
    if (!pendingExportBlock) {
        return false;
    }
    for (char ch : trimmed) {
        if (ch == '{') {
            ++exportBraceDepth;
        } else if (ch == '}') {
            --exportBraceDepth;
        }
        // No action required for remaining cases.
    }
    if (exportBraceDepth <= 0) {
        pendingExportBlock = false;
        return true;
    }
    return false;
}

bool handleStripDirectiveLine(const std::string& trimmed, std::string& activePrimaryModule,
    std::vector<std::string>& outImportedModules, const StripModuleOptions& opts, bool& shouldBreak)
{
    if ((trimmed == "module;") || (trimmed == "module ;")) {
        return true;
    }
    if ((trimmed == "module :private;") || (trimmed == "module:private;") || (trimmed == "module :private ;")) {
        shouldBreak = opts.stopAtPrivateFragment;
        return true;
    }
    if ((trimmed.rfind("export module ", 0) == 0) || (trimmed.rfind("module ", 0) == 0)) {
        handleModuleDeclLine(trimmed, activePrimaryModule, outImportedModules, opts);
        return true;
    }
    if ((trimmed.rfind("import ", 0) == 0) || (trimmed.rfind("export import ", 0) == 0)) {
        const bool isExpImp = (trimmed.rfind("export import ", 0) == 0);
        const size_t start  = isExpImp ? 14u : 7u;
        const size_t semi   = trimmed.find(';', start);
        if (semi != std::string::npos) {
            recordModuleImport(trimmed.substr(start, semi - start), isExpImp, activePrimaryModule, outImportedModules,
                opts.outExportedImports);
        }
        return true;
    }
    return false;
}

std::string stripModuleSyntaxForImport(
    const std::string& source, std::vector<std::string>& outImportedModules, const StripModuleOptions& opts = {})
{
    std::istringstream in(source);
    std::ostringstream out;
    std::string line;
    std::string activePrimaryModule;
    bool pendingExportBlock = false;
    int exportBraceDepth    = 0;

    while (std::getline(in, line)) {
        const std::string trimmed = trimWhitespace(line);
        bool shouldBreak          = false;
        if (handleStripDirectiveLine(trimmed, activePrimaryModule, outImportedModules, opts, shouldBreak)) {
            if (shouldBreak) {
                break;
            }
            out << '\n';
            continue;
        }
        if (updateExportBlockState(trimmed, pendingExportBlock, exportBraceDepth)) {
            out << '\n';
            continue;
        }
        out << ((trimmed.rfind("export ", 0) == 0) ? line.substr(line.find("export ") + 7u) : line) << '\n';
    }
    return out.str();
}

std::string buildModulePrefix(const std::string& moduleName)
{
    std::string modPrefix = "__centurion_mod_";
    for (char c : moduleName) {
        const bool isAlnum = ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9'));
        modPrefix.push_back(isAlnum ? c : '_');
    }
    modPrefix.push_back('_');
    return modPrefix;
}

bool isDriverIdentStart(char c)
{
    return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || (c == '_');
}

void copyQuotedLiteral(const std::string& source, size_t& i, std::string& out)
{
    const char quote = source[i];
    out.push_back(source[i++]);
    while (i < source.size()) {
        if ((source[i] == '\\') && ((i + 1) < source.size())) {
            out.push_back(source[i++]);
            out.push_back(source[i++]);
            continue;
        }
        const char ch = source[i++];
        out.push_back(ch);
        if (ch == quote) {
            break;
        }
    }
}

std::string isolateModuleSymbols(
    const std::string& source, const std::string& moduleName, const std::unordered_set<std::string>& symbolsToIsolate)
{
    if (moduleName.empty() || symbolsToIsolate.empty()) {
        return source;
    }
    const std::string modPrefix = buildModulePrefix(moduleName);
    std::string out;
    out.reserve(source.size() + 64u);
    for (size_t i = 0; i < source.size();) {
        if ((source[i] == '"') || (source[i] == '\'')) {
            copyQuotedLiteral(source, i, out);
            continue;
        }
        if (isDriverIdentStart(source[i])) {
            const size_t start = i;
            while (
                (i < source.size()) && (isDriverIdentStart(source[i]) || ((source[i] >= '0') && (source[i] <= '9')))) {
                ++i;
            }
            const std::string ident = source.substr(start, i - start);
            if (symbolsToIsolate.contains(ident)) {
                out.append(modPrefix);
            }
            out.append(ident);
            continue;
        }
        out.push_back(source[i++]);
    }
    return out;
}

bool loadHeaderUnitFromDisk(const std::string& hdrPath, const CompileOptions& options, ModuleInterface& outModule)
{
    std::vector<std::filesystem::path> hdrDirs;
    const std::filesystem::path inputParent = std::filesystem::path(options.inputPath).parent_path();
    if (!inputParent.empty()) {
        hdrDirs.push_back(inputParent);
    }
    for (const std::string& d : options.includeDirs) {
        hdrDirs.emplace_back(d);
    }
    for (const std::string& d : options.systemIncludeDirs) {
        hdrDirs.emplace_back(d);
    }
    for (const std::filesystem::path& dir : hdrDirs) {
        std::ifstream f(dir / hdrPath);
        if (!f) {
            continue;
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        outModule                = ModuleInterface {};
        outModule.moduleName     = hdrPath;
        outModule.isHeaderUnit   = true;
        outModule.exportedSource = ss.str();
        return true;
    }
    return false;
}

bool loadHeaderUnit(const std::string& hdrPath, const CompileOptions& options, ModuleInterface& outModule)
{
    const decltype((options.inMemoryModules).end()) memIt = options.inMemoryModules.find(hdrPath);
    if (memIt != options.inMemoryModules.end()) {
        if (ModuleInterface::deserialize(memIt->second, outModule)) {
            return true;
        }
        outModule                = ModuleInterface {};
        outModule.moduleName     = hdrPath;
        outModule.isHeaderUnit   = true;
        outModule.exportedSource = memIt->second;
        return true;
    }
    return loadHeaderUnitFromDisk(hdrPath, options, outModule);
}

bool synthesizeStdModule(const std::string& moduleName, const CompileOptions& options, ModuleInterface& outModule)
{
    std::ostringstream synth;
    const char* stdHeaders[] = { "version", "cstddef", "cstdint", "climits", "cfloat", "limits", "type_traits",
        "concepts", "compare", "utility", "tuple", "array", "span", "string_view", "string", "vector", "memory",
        "optional", "variant", "expected", "functional", "iterator", "algorithm", "numeric", "bit", "exception", "new",
        "typeinfo", "source_location", "coroutine", "cstring", "cmath", "cstdlib", "cstdio" };
    for (const char* hdr : stdHeaders) {
        synth << "#include <" << hdr << ">\n";
    }
    if (moduleName == "std.compat") {
        const char* cHeaders[] = { "stddef.h", "stdint.h", "limits.h", "float.h" };
        for (const char* hdr : cHeaders) {
            synth << "#include <" << hdr << ">\n";
        }
    }
    compiler::diag::DiagnosticsEngine ppDiag;
    compiler::lex::Preprocessor pp(ppDiag, options.mode == compiler::target::TargetMode::FreestandingKernel);
    if (options.noExceptions) {
        pp.undefineMacro("__cpp_exceptions");
    } else {
        pp.defineMacro("__cpp_exceptions", "199711L");
    }
    if (options.noRtti) {
        pp.undefineMacro("__cpp_rtti");
    } else {
        pp.defineMacro("__cpp_rtti", "199711L");
    }
    defineTargetPredefinedMacros(pp, options.targetTriple);
    for (const std::string& inc : options.includeDirs) {
        pp.addIncludeDir(inc);
    }
    for (const std::string& sysInc : options.systemIncludeDirs) {
        pp.addSystemIncludeDir(sysInc);
    }
    for (const auto& [k, v] : options.defines) {
        pp.defineMacro(k, v);
    }
    const std::string expanded = pp.preprocess("<" + moduleName + ">", synth.str());
    if (ppDiag.hasErrors() || expanded.empty()) {
        return false;
    }
    outModule.moduleName     = moduleName;
    outModule.isInterface    = true;
    outModule.exportedSource = expanded;
    return true;
}

bool loadBmiFromDisk(const std::string& moduleName, const CompileOptions& options, ModuleInterface& outModule)
{
    std::vector<std::filesystem::path> dirs;
    const std::filesystem::path inputParent = std::filesystem::path(options.inputPath).parent_path();
    if (!inputParent.empty()) {
        dirs.push_back(inputParent);
    }
    for (const std::string& d : options.moduleSearchDirs) {
        dirs.emplace_back(d);
    }
    std::string sanitized = moduleName;
    std::replace(sanitized.begin(), sanitized.end(), ':', '-');
    const std::vector<std::string> candidates
        = { moduleName + ".pcm", moduleName + ".bmi", sanitized + ".pcm", sanitized + ".bmi" };
    for (const std::filesystem::path& dir : dirs) {
        for (const std::string& fileName : candidates) {
            std::ifstream f(dir / fileName, std::ios::binary);
            if (!f) {
                continue;
            }
            std::ostringstream ss;
            ss << f.rdbuf();
            return ModuleInterface::deserialize(ss.str(), outModule);
        }
    }
    return false;
}

bool resolveModuleInterface(const std::string& moduleName, const CompileOptions& options, ModuleInterface& outModule)
{
    if (moduleName.rfind("__hdr__:", 0) == 0) {
        return loadHeaderUnit(moduleName.substr(8u), options, outModule);
    }
    const decltype((options.inMemoryModules).end()) memIt = options.inMemoryModules.find(moduleName);
    if (memIt != options.inMemoryModules.end()) {
        return ModuleInterface::deserialize(memIt->second, outModule);
    }
    if (loadBmiFromDisk(moduleName, options, outModule)) {
        return true;
    }
    if ((moduleName == "std") || (moduleName == "std.compat")) {
        return synthesizeStdModule(moduleName, options, outModule);
    }
    return false;
}

void collectBmiSymbols(const ModuleInterface& bmi, bool isImplOwner, ModuleImportState& state)
{
    if (!isImplOwner) {
        for (const std::string& priv : bmi.privateSymbols) {
            state.privateImported.insert(priv);
        }
    }
    for (const ModuleSymbolRecord& rec : bmi.symbols) {
        if (rec.isExported) {
            state.exportedImported.insert(rec.name);
        }
    }
}

bool loadModuleGraphIterative(const std::vector<std::string>& initialModules, const CompileOptions& options,
    compiler::diag::DiagnosticsEngine& diagnostics, ModuleImportState& state)
{
    struct PendingMod {
        std::string name;
        bool isImplOwner { false };
    };
    std::vector<PendingMod> worklist;
    for (size_t i = initialModules.size(); i > 0u; --i) {
        const std::string& name = initialModules[i - 1u];
        const bool isImplOwner
            = (!state.declaredIsInterface && !state.declaredMod.empty() && (name == state.declaredMod));
        worklist.push_back(PendingMod { name, isImplOwner });
    }
    while (!worklist.empty()) {
        const PendingMod cur = std::move(worklist.back());
        worklist.pop_back();
        if (state.visited.contains(cur.name)) {
            continue;
        }
        state.visited.insert(cur.name);
        ModuleInterface bmi;
        if (!resolveModuleInterface(cur.name, options, bmi)) {
            const std::string diagName = (cur.name.rfind("__hdr__:", 0) == 0) ? cur.name.substr(8u) : cur.name;
            diagnostics.emitError(
                compiler::diag::DiagnosticId::ModuleNotFound, compiler::diag::SourceLocation { 1, 1, 0 }, diagName);
            return false;
        }
        collectBmiSymbols(bmi, cur.isImplOwner, state);
        std::vector<std::string> nested;
        const std::string modBody = ((cur.name == "std") || (cur.name == "std.compat"))
            ? bmi.exportedSource
            : stripModuleSyntaxForImport(bmi.exportedSource, nested);
        state.injected << modBody << "\n";
        for (const std::string& n : nested) {
            worklist.push_back(PendingMod { n, false });
        }
        for (const std::string& e : bmi.exportedImports) {
            worklist.push_back(PendingMod { e, false });
        }
    }
    return true;
}

bool checkPrivateModuleTokens(const std::vector<compiler::lex::Token>& callerTokens,
    const std::unordered_set<std::string>& privateSyms, compiler::diag::DiagnosticsEngine& diagnostics)
{
    if (privateSyms.empty()) {
        return true;
    }
    for (const compiler::lex::Token& tok : callerTokens) {
        if ((tok.kind == compiler::lex::TokenKind::Identifier) && privateSyms.contains(tok.lexeme)) {
            diagnostics.emitError(compiler::diag::DiagnosticId::ModulePrivateAccess, tok.location, tok.lexeme);
            return false;
        }
    }
    return true;
}

void appendUniqueString(std::vector<std::string>& dst, const std::string& val)
{
    if (std::find(dst.begin(), dst.end(), val) == dst.end()) {
        dst.push_back(val);
    }
}

void populateBmiMetadata(const compiler::parse::TranslationUnit& tu, const std::string& modName, ModuleInterface& bmi)
{
    bmi.moduleName  = modName;
    bmi.isInterface = true;
    if (tu.moduleDecl != nullptr) {
        bmi.partitionName = tu.moduleDecl->partitionName;
        bmi.isPartition   = tu.moduleDecl->isPartition;
    } else {
        const size_t colonPos = modName.find(':');
        bmi.isPartition       = (colonPos != std::string::npos);
        if (bmi.isPartition) {
            bmi.partitionName = modName.substr(colonPos + 1u);
        }
    }
    for (const compiler::parse::ImportDecl* imp : tu.imports) {
        if (imp == nullptr) {
            continue;
        }
        if (imp->isExported) {
            bmi.exportedImports.push_back(imp->moduleName);
        } else {
            bmi.directImports.push_back(imp->moduleName);
        }
    }
}

void populateBmiTypeAndVarSymbols(const compiler::parse::TranslationUnit& tu,
    const std::unordered_set<std::string>& exportedImported, ModuleInterface& bmi,
    std::unordered_set<std::string>& isolatedNames)
{
    for (const compiler::parse::StructDecl* sd : tu.structs) {
        if (!sd->isTemplateInstantiation) {
            const bool effExp = sd->isExported || exportedImported.contains(sd->name);
            bmi.symbols.push_back(ModuleSymbolRecord { sd->name, sd->qualifiedName, ModuleSymbolKind::Struct, effExp });
            if (!effExp) {
                bmi.privateSymbols.push_back(sd->name);
            }
        }
    }
    for (const compiler::parse::GlobalVarDecl* gv : tu.globals) {
        const bool effExp = gv->isExported || exportedImported.contains(gv->name);
        bmi.symbols.push_back(ModuleSymbolRecord { gv->name, gv->name, ModuleSymbolKind::Global, effExp });
        if (!effExp) {
            bmi.privateSymbols.push_back(gv->name);
            isolatedNames.insert(gv->name);
        }
    }
    for (const compiler::parse::EnumDecl* ed : tu.enums) {
        bmi.symbols.push_back(ModuleSymbolRecord { ed->name, ed->qualifiedName, ModuleSymbolKind::Enum, false });
        bmi.privateSymbols.push_back(ed->name);
    }
}

void populateBmiSymbols(const compiler::parse::TranslationUnit& tu, const compiler::target::TargetInfo& target,
    const std::unordered_set<std::string>& exportedImported, ModuleInterface& bmi,
    std::unordered_set<std::string>& isolatedNames)
{
    const compiler::hir::ABIInfo modAbi(target);
    for (const compiler::parse::FunctionDecl* fn : tu.functions) {
        const bool effExp = fn->isExported || exportedImported.contains(fn->name);
        bmi.symbols.push_back(
            ModuleSymbolRecord { fn->name, modAbi.mangleItaniumSymbol(*fn), ModuleSymbolKind::Function, effExp });
        if (!effExp) {
            bmi.privateSymbols.push_back(fn->name);
            if ((fn->linkage != compiler::parse::LinkageKind::ExternC) && (fn->name != "main")) {
                isolatedNames.insert(fn->name);
            }
        }
    }
    populateBmiTypeAndVarSymbols(tu, exportedImported, bmi, isolatedNames);
}

} // namespace

bool prepareCombinedModuleSource(std::string& combinedSource, const CompileOptions& options,
    compiler::lex::Preprocessor& preprocessor, compiler::diag::DiagnosticsEngine& diagnostics, ModuleImportState& state)
{
    std::vector<std::string> directImports;
    StripModuleOptions stripOpts;
    stripOpts.outDeclaredModule = &state.declaredMod;
    stripOpts.outIsInterface    = &state.declaredIsInterface;
    const std::string cleaned   = stripModuleSyntaxForImport(combinedSource, directImports, stripOpts);
    if (directImports.empty()) {
        return true;
    }
    compiler::diag::SourceManager callerSm;
    const uint32_t callerFileId = callerSm.addFile(options.inputPath, combinedSource);
    preprocessor.populateLineMap(callerSm, callerFileId, 0u);
    compiler::lex::Lexer callerLexer(callerSm, diagnostics, callerFileId);
    const std::vector<compiler::lex::Token> callerTokens = callerLexer.tokenize();
    if (diagnostics.hasErrors()) {
        return false;
    }
    if (!loadModuleGraphIterative(directImports, options, diagnostics, state)) {
        return false;
    }
    if (!checkPrivateModuleTokens(callerTokens, state.privateImported, diagnostics)) {
        return false;
    }
    const std::string prefix = state.injected.str();
    for (char ch : prefix) {
        if (ch == '\n') {
            ++state.prefixLines;
        }
    }
    combinedSource = prefix + cleaned;
    return true;
}

std::string buildSerializedBmi(const compiler::parse::TranslationUnit& tu, const std::string& preprocessed,
    const compiler::target::TargetInfo& target, const ModuleImportState& state)
{
    const bool isModInterface = ((tu.moduleDecl != nullptr) && tu.moduleDecl->isInterface) || state.declaredIsInterface;
    const std::string modName = ((tu.moduleDecl != nullptr) && !tu.moduleDecl->moduleName.empty())
        ? tu.moduleDecl->moduleName
        : state.declaredMod;
    if (!isModInterface || modName.empty()) {
        return "";
    }
    ModuleInterface bmi;
    populateBmiMetadata(tu, modName, bmi);
    std::unordered_set<std::string> isolatedNames;
    populateBmiSymbols(tu, target, state.exportedImported, bmi, isolatedNames);
    std::vector<std::string> dummyImports;
    std::vector<std::string> rawExported;
    StripModuleOptions opts;
    opts.stopAtPrivateFragment = true;
    opts.outExportedImports    = &rawExported;
    const std::string stripped = stripModuleSyntaxForImport(preprocessed, dummyImports, opts);
    for (const std::string& expImp : rawExported) {
        appendUniqueString(bmi.exportedImports, expImp);
    }
    for (const std::string& impName : dummyImports) {
        if (std::find(bmi.exportedImports.begin(), bmi.exportedImports.end(), impName) == bmi.exportedImports.end()) {
            appendUniqueString(bmi.directImports, impName);
        }
    }
    bmi.exportedSource = isolateModuleSymbols(stripped, bmi.moduleName, isolatedNames);
    return bmi.serialize();
}

} // namespace compiler::driver
/// @endcond
