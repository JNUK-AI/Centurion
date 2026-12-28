/**
 * @file Preprocessor.cpp
 * @brief C++23 translation phase 4 preprocessor driver and line-map emission.
 */
#include "PreprocessorInternal.hpp"

#include <limits>

namespace compiler::lex {

namespace {

/**
 * @brief Apply an elif or elifdef/elifndef transition to the top conditional frame.
 * @tparam Frame Conditional stack frame type.
 * @param top Top frame reference.
 * @param cond True when branch condition holds.
 */
template <typename Frame> void applyElifFrame(Frame& top, bool cond)
{
    const bool hit      = top.parentActive && !top.branchTaken && cond;
    top.currentlyActive = hit;
    top.branchTaken     = top.branchTaken || hit;
}

/**
 * @brief Apply an existing-frame conditional directive (elif/elifdef/elifndef/else/endif).
 * @tparam Frame Conditional stack frame type.
 * @tparam IsDefFn Predicate checking whether a macro is defined.
 * @tparam EvalCondFn Predicate evaluating a #elif constant expression.
 * @param condStack Non-empty conditional stack.
 * @param cmd Directive keyword.
 * @param argClean Comment-stripped directive argument.
 * @param isDefFn Macro definition callback.
 * @param evalCondFn Expression evaluation callback.
 */
template <typename Frame, typename IsDefFn, typename EvalCondFn>
void updateTopCondFrame(std::vector<Frame>& condStack, std::string_view cmd, std::string_view argClean,
    const IsDefFn& isDefFn, const EvalCondFn& evalCondFn)
{
    if (cmd == "elif") {
        applyElifFrame(condStack.back(), evalCondFn(argClean));
    } else if ((cmd == "elifdef") || (cmd == "elifndef")) {
        const bool hasMacro = isDefFn(trimSpaces(argClean));
        applyElifFrame(condStack.back(), (cmd == "elifdef") ? hasMacro : !hasMacro);
    } else if (cmd == "else") {
        condStack.back().currentlyActive = condStack.back().parentActive && !condStack.back().branchTaken;
        condStack.back().branchTaken     = true;
    } else if (cmd == "endif") {
        condStack.pop_back();
    } else {
        // Non-closing directive handled by caller.
    }
}

/**
 * @brief Apply one conditional inclusion directive to condStack.
 * @tparam Frame Conditional stack frame type.
 * @tparam IsDefFn Predicate checking whether a macro is defined.
 * @tparam EvalCondFn Predicate evaluating a #if/#elif constant expression.
 * @param condStack Active conditional stack.
 * @param cmd Directive keyword.
 * @param argClean Comment-stripped directive argument.
 * @param isDefFn Macro definition callback.
 * @param evalCondFn Expression evaluation callback.
 */
template <typename Frame, typename IsDefFn, typename EvalCondFn>
void dispatchConditionalDirective(std::vector<Frame>& condStack, std::string_view cmd, std::string_view argClean,
    const IsDefFn& isDefFn, const EvalCondFn& evalCondFn)
{
    const bool parent = condStack.empty() || condStack.back().currentlyActive;
    if ((cmd == "ifdef") || (cmd == "ifndef")) {
        const bool hasMacro = isDefFn(trimSpaces(argClean));
        const bool active   = parent && ((cmd == "ifdef") ? hasMacro : !hasMacro);
        condStack.push_back(Frame { parent, active, active });
        return;
    }
    if (cmd == "if") {
        const bool active = parent && evalCondFn(argClean);
        condStack.push_back(Frame { parent, active, active });
        return;
    }
    if (!condStack.empty()) {
        updateTopCondFrame(condStack, cmd, argClean, isDefFn, evalCondFn);
    }
}

/**
 * @brief Saved buffer-level line and file context restored when leaving processBuffer.
 */
struct SavedBufferContext {
    std::string logicalFile; ///< Caller logical file path.
    int64_t lineDelta; ///< Caller line directive offset.
    size_t physicalLine; ///< Caller one-based physical line number.
};

/**
 * @brief Mutable line emission context passed to emitActiveLogicalLine.
 */
struct ActiveLineEmitter {
    const LogicalLines& logical; ///< Full logical line table.
    size_t& lineIdx; ///< Current logical line index.
    std::string_view effectiveLine; ///< Effective line text after directive-comment trimming.
    LineLexState& lexState; ///< Persistent cross-line lexical state.
    std::string& outText; ///< Destination output buffer.
};

/**
 * @brief Emit one expanded or joined active logical line into outText.
 * @tparam ExpandFn Macro expansion callback.
 * @tparam FuncPred Predicate identifying function-like macros.
 * @param em Active line emission context.
 * @param expandFn Macro expansion callback.
 * @param funcPred Function-like macro predicate.
 * @return True when joined newlines were already appended.
 */
template <typename ExpandFn, typename FuncPred>
bool emitActiveLogicalLine(ActiveLineEmitter& em, const ExpandFn& expandFn, const FuncPred& funcPred)
{
    if (em.lexState.inRawString) {
        em.outText.append(em.effectiveLine);
        return false;
    }
    bool scanBlk        = em.lexState.inBlockComment;
    const int openDepth = scanLineMacroParenDepth(em.effectiveLine, scanBlk, funcPred);
    if ((openDepth > 0) && !scanBlk) {
        size_t extraNewlines     = 0;
        const std::string joined = joinMultilineMacroCall(em.logical, em.lineIdx, scanBlk, openDepth, extraNewlines);
        em.outText.append(expandFn(joined));
        em.outText.append(extraNewlines + 1u, '\n');
        em.lexState.inBlockComment = scanBlk;
        return true;
    }
    em.outText.append(expandFn(em.effectiveLine));
    return false;
}

/**
 * @brief Dispatch one active non-conditional directive via include or simple handlers.
 * @tparam IncludeCb Callback handling #include and #include_next.
 * @tparam SimpleCb Callback handling all other active directives.
 * @param call Active directive metadata.
 * @param includeCb Include handler callback.
 * @param simpleCb Simple directive handler callback.
 * @return False if include resolution failed and processing must stop.
 */
template <typename IncludeCb, typename SimpleCb>
bool runActiveNonCondDirective(const ActiveDirectiveCall& call, const IncludeCb& includeCb, const SimpleCb& simpleCb)
{
    if ((call.cmd == "include") || (call.cmd == "include_next")) {
        return includeCb(call.arg, call.logicalLine, call.cmd == "include_next");
    }
    simpleCb(call);
    return true;
}

/**
 * @brief Execute define/undef mutation against a macro table and parser helper.
 * @tparam MacroMap Macro dictionary type.
 * @tparam MacroDefT Stored macro definition value type.
 * @param macros Active macro map.
 * @param isDef True for #define, false for #undef.
 * @param arg Comment-stripped directive argument.
 */
template <typename MacroMap, typename MacroDefT>
void applyMacroDirective(MacroMap& macros, bool isDef, std::string_view arg)
{
    if (!isDef) {
        macros.erase(std::string(trimSpaces(arg)));
        return;
    }
    ParsedMacroDef p = parseDefinePayload(arg);
    if (!p.name.empty()) {
        macros[std::move(p.name)]
            = MacroDefT { p.isFunctionLike, std::move(p.params), p.isVariadic, std::move(p.body) };
    }
}

/**
 * @brief Bundle of per-buffer callbacks passed to stepPreprocessedLine.
 * @tparam CondCb Callback dispatching conditional directives.
 * @tparam IncCb Callback handling #include/#include_next.
 * @tparam SimpleCb Callback handling non-include active directives.
 * @tparam ExpandCb Callback expanding macros in a line.
 * @tparam FuncPred Predicate identifying function-like macros.
 */
template <typename CondCb, typename IncCb, typename SimpleCb, typename ExpandCb, typename FuncPred>
struct LineStepCallbacks {
    const CondCb& condCb; ///< Conditional directive handler.
    const IncCb& incCb; ///< Include directive handler.
    const SimpleCb& simpleCb; ///< Simple directive handler.
    const ExpandCb& expandCb; ///< Macro expansion callback.
    const FuncPred& funcPred; ///< Function-like macro predicate.
};

/**
 * @brief Mutable buffer loop state updated by stepPreprocessedLine.
 */
struct LineStepState {
    std::string_view filePath; ///< Physical file path being preprocessed.
    const LogicalLines& logical; ///< Spliced logical lines.
    size_t& lineIdx; ///< Current logical line index.
    LineLexState& lexState; ///< Cross-line lexical state.
    std::string& outText; ///< Preprocessed output buffer.
    uint32_t& outLine; ///< Output line counter.
    bool isActive; ///< True when enclosing conditional stack is active.
    uint32_t logicalLine; ///< Logical line number for current line.
};

/**
 * @brief Process one logical line (directive or normal code) inside processBuffer.
 * @tparam Cbs LineStepCallbacks bundle type.
 * @param st Active line step state.
 * @param cbs Callback bundle.
 * @return False if processing must abort after an unresolvable include.
 */
template <typename Cbs> bool stepPreprocessedLine(LineStepState& st, const Cbs& cbs)
{
    const std::string_view trimmed = trimSpaces(st.logical.text[st.lineIdx]);
    if (isDirectiveStartLine(st.lexState, trimmed)) {
        std::string_view cmd;
        const std::string argClean            = parseDirectiveHeader(trimmed, st.lexState.inBlockComment, cmd);
        st.lexState.blockCommentFromDirective = st.lexState.blockCommentFromDirective || st.lexState.inBlockComment;
        if (isConditionalDirective(cmd)) {
            cbs.condCb(cmd, argClean);
        } else if (st.isActive) {
            const ActiveDirectiveCall call { cmd, argClean, st.filePath, st.logicalLine,
                st.logical.endRaw[st.lineIdx] };
            if (!runActiveNonCondDirective(call, cbs.incCb, cbs.simpleCb)) {
                return false;
            }
        } else {
            // Inactive non-conditional directive emits a blank line.
        }
        st.outText.push_back('\n');
        ++st.outLine;
        return true;
    }
    std::string_view effectiveLine;
    if (stripPendingDirectiveComment(st.logical.text[st.lineIdx], st.lexState, effectiveLine)) {
        if (st.isActive) {
            const size_t beforeLen = st.outText.size();
            ActiveLineEmitter em { st.logical, st.lineIdx, effectiveLine, st.lexState, st.outText };
            const bool joined = emitActiveLogicalLine(em, cbs.expandCb, cbs.funcPred);
            st.outLine += countAppendedNewlines(st.outText, beforeLen);
            if (joined) {
                return true;
            }
        }
        trackCrossLineState(effectiveLine, st.lexState);
    }
    st.outText.push_back('\n');
    ++st.outLine;
    return true;
}

/**
 * @brief Resolve and recurse into a #include or #include_next header target.
 * @tparam ExpCb Macro expansion callback.
 * @tparam ResolveCb Header resolver callback returning true with resolved path and content.
 * @tparam EnterCb Callback recursing into an included buffer when not guarded by pragma once.
 * @param arg Directive argument text.
 * @param expCb Macro expansion callback.
 * @param resolveCb Header resolution callback.
 * @param enterCb Buffer entry callback.
 * @param outHeaderName Populated with unquoted header name for missing-include diagnostics.
 * @return True when include succeeded, false when not found.
 */
template <typename ExpCb, typename ResolveCb, typename EnterCb>
bool handleIncludeDirective(std::string_view arg, const ExpCb& expCb, const ResolveCb& resolveCb,
    const EnterCb& enterCb, std::string& outHeaderName)
{
    const std::string incStorage  = needsIncludeMacroExpand(arg) ? expCb(arg) : std::string(arg);
    const ParsedIncludeArg target = parseIncludeTarget(trimSpaces(incStorage));
    outHeaderName                 = target.headerName;
    std::string resolved;
    std::string content;
    if (target.headerName.empty() || !resolveCb(target.headerName, target.isSystem, resolved, content)) {
        return false;
    }
    enterCb(resolved, content);
    return true;
}

/**
 * @brief Mutable buffer-traversal state shared across processBuffer helpers.
 */
struct DirectiveLineEnv {
    std::string_view filePath; ///< Current physical file path.
    const LogicalLines& logical; ///< Spliced logical lines table.
    LineLexState& lexState; ///< Persistent cross-line lexical state.
    std::string& outText; ///< Destination output buffer.
};

/**
 * @brief RAII guard saving and restoring Preprocessor logical file and line state.
 */
struct BufferContextGuard {
    std::string& logicalFile; ///< Active logical file reference.
    int64_t& lineDelta; ///< Active line delta reference.
    size_t& physicalLine; ///< Active physical line reference.
    SavedBufferContext saved; ///< Captured caller state.

    /**
     * @brief Capture current state and switch to filePath starting at line 1.
     * @param lf Active logical file reference.
     * @param ld Active line delta reference.
     * @param pl Active physical line reference.
     * @param filePath New buffer file path.
     */
    BufferContextGuard(std::string& lf, int64_t& ld, size_t& pl, std::string_view filePath)
        : logicalFile(lf)
        , lineDelta(ld)
        , physicalLine(pl)
        , saved { lf, ld, pl }
    {
        logicalFile  = std::string(filePath);
        lineDelta    = 0;
        physicalLine = 1;
    }

    /**
     * @brief Restore caller buffer context on scope exit.
     */
    ~BufferContextGuard() noexcept
    {
        logicalFile  = saved.logicalFile;
        lineDelta    = saved.lineDelta;
        physicalLine = saved.physicalLine;
    }

    BufferContextGuard(const BufferContextGuard&)            = delete;
    BufferContextGuard& operator=(const BufferContextGuard&) = delete;
    BufferContextGuard(BufferContextGuard&&)                 = delete;
    BufferContextGuard& operator=(BufferContextGuard&&)      = delete;
};

/**
 * @brief Loop over all spliced logical lines using pre-bound directive and expansion callbacks.
 * @tparam Cbs LineStepCallbacks bundle type.
 * @tparam Frame Conditional stack frame type.
 * @tparam OriginCb Callback recording origin mapping before active non-directive lines.
 * @param env Mutable buffer traversal environment.
 * @param condStack Active conditional stack.
 * @param outLine Physical output line counter.
 * @param cbs Pre-bound directive/expansion callbacks.
 * @param onOrigin Origin recording callback returning current logical line number.
 */
template <typename Cbs, typename Frame, typename OriginCb>
void runBufferLines(
    DirectiveLineEnv& env, std::vector<Frame>& condStack, uint32_t& outLine, const Cbs& cbs, const OriginCb& onOrigin)
{
    for (size_t lineIdx = 0; lineIdx < env.logical.text.size(); ++lineIdx) {
        const uint32_t logicalLine = onOrigin(lineIdx, env.lexState, condStack);
        const bool isActive        = condStack.empty() || condStack.back().currentlyActive;
        LineStepState st { env.filePath, env.logical, lineIdx, env.lexState, env.outText, outLine, isActive,
            logicalLine };
        if (!stepPreprocessedLine(st, cbs)) {
            return;
        }
    }
}

/**
 * @brief Bundle of diagnostic context and line number for include-not-found reporting.
 */
struct IncludeDiagTarget {
    const DirectiveDiagCtx& ctx; ///< Diagnostic sink and source manager.
    uint32_t logicalLine; ///< One-based logical line of the include directive.
};

/**
 * @brief Resolve an include directive and emit IncludeNotFound if resolution fails.
 * @tparam ExpCb Macro expansion callback.
 * @tparam ResolveCb Header resolver callback.
 * @tparam EnterCb Recursive buffer entry callback.
 * @param arg Directive argument text.
 * @param diag Diagnostic target for missing headers.
 * @param expCb Macro expansion callback.
 * @param resolveCb Header resolution callback.
 * @param enterCb Buffer entry callback.
 * @return True on success, false after emitting IncludeNotFound.
 */
template <typename ExpCb, typename ResolveCb, typename EnterCb>
bool handleIncludeWithDiag(std::string_view arg, const IncludeDiagTarget& diag, const ExpCb& expCb,
    const ResolveCb& resolveCb, const EnterCb& enterCb)
{
    std::string hdr;
    if (handleIncludeDirective(arg, expCb, resolveCb, enterCb, hdr)) {
        return true;
    }
    const compiler::diag::SourceLocation loc
        = makeDirectiveLoc(diag.ctx.sourceManager, diag.ctx.logicalFile, diag.logicalLine);
    diag.ctx.diagnostics.emitError(compiler::diag::DiagnosticId::IncludeNotFound, loc, hdr);
    return false;
}

/**
 * @brief Check whether id names a function-like macro in macros.
 * @tparam MacroMap Active macro dictionary type.
 * @param macros Macro map.
 * @param id Identifier token view.
 * @return True when id exists and is function-like.
 */
template <typename MacroMap> bool isFunctionLikeMacroName(const MacroMap& macros, std::string_view id)
{
    const typename MacroMap::const_iterator mit = macros.find(std::string(id));
    return (mit != macros.end()) && mit->second.isFunctionLike;
}

} // namespace

Preprocessor::Preprocessor(
    compiler::diag::DiagnosticsEngine& diagnostics, bool isFreestanding, compiler::diag::SourceManager* sourceManager)
    : diagnostics_(diagnostics)
    , sourceManager_(sourceManager)
{
    size_t predefCount                 = 0;
    const PredefinedMacroEntry* predef = getPredefinedMacros(predefCount);
    for (size_t i = 0; i < predefCount; ++i) {
        const PredefinedMacroEntry& entry = predef[i];
        defineMacro(std::string(entry.name), std::string(entry.value));
    }
    defineMacro("__STDC_HOSTED__", isFreestanding ? "0" : "1");
    if (isFreestanding) {
        defineMacro("__VICTORIOS_KERNEL__", "1");
    } else {
        defineMacro("__cpp_exceptions", "199711L");
        defineMacro("__cpp_rtti", "199711L");
    }
}

void Preprocessor::addIncludeDir(std::string path)
{
    includeDirs_.push_back(std::move(path));
}

void Preprocessor::addSystemIncludeDir(std::string path)
{
    systemIncludeDirs_.push_back(std::move(path));
}

void Preprocessor::defineMacro(std::string name, std::string value)
{
    MacroDef def;
    def.isFunctionLike       = false;
    def.body                 = std::move(value);
    macros_[std::move(name)] = std::move(def);
}

void Preprocessor::undefineMacro(std::string_view name)
{
    macros_.erase(std::string(name));
}

std::string Preprocessor::preprocess(std::string_view inputPath, std::string_view source)
{
    pragmaOnceFiles_.clear();
    lineMap_.clear();
    outLine_            = 1u;
    hasLastMap_         = false;
    lastMappedPhysLine_ = 1u;
    lastMappedOrigLine_ = 1u;
    lastMappedFile_.clear();
    counter_             = 0;
    logicalFile_         = std::string(inputPath);
    lineDelta_           = 0;
    currentPhysicalLine_ = 1;
    std::string out;
    out.reserve(source.size());
    processBuffer(inputPath, source, out, 0);
    return out;
}

const std::vector<PreprocessedLineMapEntry>& Preprocessor::lineMap() const
{
    return lineMap_;
}

void Preprocessor::populateLineMap(
    compiler::diag::SourceManager& sourceManager, uint32_t fileId, uint32_t physicalLineOffset) const
{
    std::vector<compiler::diag::LineMapEntry> mapped;
    mapped.reserve(lineMap_.size());
    std::unordered_map<std::string, uint32_t> fileIds;
    const uint32_t maxU32 = std::numeric_limits<uint32_t>::max();
    for (const PreprocessedLineMapEntry& entry : lineMap_) {
        decltype((fileIds).end()) it = fileIds.find(entry.originPath);
        uint32_t originId            = 0u;
        if (it == fileIds.end()) {
            originId = sourceManager.getOrAddVirtualFile(entry.originPath);
            fileIds.emplace(entry.originPath, originId);
        } else {
            originId = it->second;
        }
        const uint32_t shiftedPhys = (entry.physicalLine <= (maxU32 - physicalLineOffset))
            ? (entry.physicalLine + physicalLineOffset)
            : maxU32;
        mapped.push_back(compiler::diag::LineMapEntry { shiftedPhys, originId, entry.originLine });
    }
    sourceManager.setLineMap(fileId, std::move(mapped));
}

void Preprocessor::recordOrigin(std::string_view originFile, uint32_t originLine)
{
    const uint32_t safeOriginLine = (originLine == 0u) ? 1u : originLine;
    // Emit a new entry only when the file changes or the line delta jumps.
    if (hasLastMap_ && (originFile == lastMappedFile_)) {
        const uint64_t expectedLine
            = static_cast<uint64_t>(lastMappedOrigLine_) + static_cast<uint64_t>(outLine_ - lastMappedPhysLine_);
        if (expectedLine == static_cast<uint64_t>(safeOriginLine)) {
            return;
        }
    }
    if (!lineMap_.empty() && (lineMap_.back().physicalLine == outLine_)) {
        lineMap_.back().originPath = std::string(originFile);
        lineMap_.back().originLine = safeOriginLine;
    } else {
        lineMap_.push_back(PreprocessedLineMapEntry { outLine_, std::string(originFile), safeOriginLine });
    }
    hasLastMap_         = true;
    lastMappedPhysLine_ = outLine_;
    lastMappedOrigLine_ = safeOriginLine;
    lastMappedFile_     = std::string(originFile);
}

void Preprocessor::appendOutput(std::string& outText, std::string_view chunk)
{
    outText.append(chunk);
    for (char ch : chunk) {
        if (ch == '\n') {
            ++outLine_;
        }
    }
}

/// @cond INTERNAL
template <typename MacroMapT, typename MacroDefT, typename ExpandFn> struct SimpleDirectiveTarget {
    MacroMapT& macros;
    int64_t& lineDelta;
    std::string& logicalFile;
    std::unordered_set<std::string>& pragmaOnceFiles;
    const DirectiveDiagCtx& diagCtx;
    const ExpandFn& expandFn;
    std::string& outText;
};

template <typename MacroMapT, typename MacroDefT, typename ExpandFn>
void dispatchSimpleDirective(
    const ActiveDirectiveCall& call, const SimpleDirectiveTarget<MacroMapT, MacroDefT, ExpandFn>& t)
{
    if (call.cmd == "pragma") {
        if ((call.arg == "once") && !call.filePath.empty()) {
            t.pragmaOnceFiles.insert(canonicalPathOrRaw(call.filePath));
            return;
        }
        const std::string_view marker = formatVisibilityPragmaMarker(call.arg);
        if (!marker.empty()) {
            t.outText.append(marker);
        }
    } else if ((call.cmd == "warning") || (call.cmd == "error")) {
        emitDirectiveDiagnostic(t.diagCtx, call.cmd == "error", call.logicalLine, call.arg);
    } else if (call.cmd == "line") {
        applyLineDirectivePayload(t.expandFn(call.arg), call.endRawLine, t.lineDelta, t.logicalFile);
    } else if ((call.cmd == "define") || (call.cmd == "undef")) {
        applyMacroDirective<MacroMapT, MacroDefT>(t.macros, call.cmd == "define", call.arg);
    } else {
        // Unknown or ignored directive emits a preserved blank line.
    }
}

/// @endcond

void Preprocessor::processBuffer(std::string_view filePath, std::string_view text, std::string& outText, int depth)
{
    if (!checkIncludeDepth(diagnostics_, depth)) {
        return;
    }
    const BufferContextGuard guard(logicalFile_, lineDelta_, currentPhysicalLine_, filePath);
    const LogicalLines logical = splitLogicalLines(text);
    std::vector<CondFrame> condStack;
    LineLexState lexState;
    DirectiveLineEnv env { filePath, logical, lexState, outText };
    const DirectiveDiagCtx diagCtx { diagnostics_, sourceManager_, logicalFile_ };
    const auto expCb      = [this](std::string_view f) { return expandMacros(f); };
    const auto isFuncCall = [this](std::string_view id) { return isFunctionLikeMacroName(macros_, id); };
    const auto condCb     = [this, &condStack, filePath](std::string_view cmd, std::string_view arg) {
        dispatchConditionalDirective(
            condStack, cmd, arg, [this](std::string_view n) { return isMacroDefined(n); },
            [this, filePath](std::string_view e) { return evaluateCondition(e, filePath); });
    };
    const auto incCb
        = [this, &diagCtx, &expCb, filePath, &outText, depth](std::string_view arg, uint32_t lLine, bool next) {
              const auto res = [&](std::string_view h, bool s, std::string& r, std::string& c) {
                  return resolveInclude(filePath, h, s, r, c, next);
              };
              const auto ent = [&](const std::string& r, const std::string& c) {
                  if (!pragmaOnceFiles_.contains(r)) {
                      processBuffer(r, c, outText, depth + 1);
                  }
              };
              return handleIncludeWithDiag(arg, IncludeDiagTarget { diagCtx, lLine }, expCb, res, ent);
          };
    using MacroMapT     = std::unordered_map<std::string, MacroDef>;
    const auto simpleCb = [this, &diagCtx, &expCb, &outText](const ActiveDirectiveCall& call) {
        const SimpleDirectiveTarget<MacroMapT, MacroDef, decltype(expCb)> target { macros_, lineDelta_, logicalFile_,
            pragmaOnceFiles_, diagCtx, expCb, outText };
        dispatchSimpleDirective<MacroMapT, MacroDef, decltype(expCb)>(call, target);
    };
    const auto onOrigin = [this, &logical](size_t idx, const LineLexState& st, const std::vector<CondFrame>& cs) {
        currentPhysicalLine_ = logical.startRaw[idx];
        const uint32_t lLine = computeLogicalLine(currentPhysicalLine_, lineDelta_);
        if (shouldRecordLineOrigin(cs.empty() || cs.back().currentlyActive, st, logical.text[idx])) {
            recordOrigin(logicalFile_, lLine);
        }
        return lLine;
    };
    runBufferLines(
        env, condStack, outLine_, LineStepCallbacks { condCb, incCb, simpleCb, expCb, isFuncCall }, onOrigin);
}

} // namespace compiler::lex
