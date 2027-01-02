/*
 * Copyright (C) 2020-2022 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "gas.h"
#include "../constants.h"
#include <qt_utils/utils.h>
#include <QDebug>

namespace  QSynedit {

const QSet<QString> GASSyntaxer::Directives {
#if defined(ARCH_X86_64) || defined(ARCH_X86)
    "section","global","extern","segment",
    "db","dw","dd","dq","dt","do","dy","dz",
    "resb","resw","resd","resq","rest","reso","resy","resz",
    "equ","times","byte","word","dword","qword","tword",
    "xmmword","ymmword","zmmword","fword","tbyte","oword","ptr",
#endif
    ".lcomm",".largecomm","value"
    ".intel_style",".att_syntax",
    ".intel_mnemonic",".att_mnemonic",
    ".tfloat",".hfloat",".bfloat16",
#ifdef Q_OS_WIN
    ".seh_proc",".seh_endprologue",".seh_handler",
    ".seh_eh",".seh_32",".seh_no32",".seh_endproc",
    ".seh_setframe",".seh_stackalloc",".seh_pushreg",
    ".seh_savereg",".seh_savemm",".seh_savexmm",
    ".seh_pushframe",".seh_scope",
#else // Unix
    ".cfi_sections",".cfi_startproc",".cfi_endproc",
    ".cfi_personality",".cfi_personality_id",".cfi_fde_data",
    ".cfi_lsda",".cfi_inline_lsda",".cfi_def_cfa",
    ".cfi_def_cfa_register",".cfi_def_cfa_offset",".cfi_adjust_cfa_offset",
    ".cfi_offset",".cfi_val_offset",".cfi_rel_offset",
    ".cfi_register",".cfi_restore",".cfi_undefined",
    ".cfi_same_value",".cfi_remember_state",".cfi_restore_state",
    ".cfi_return_column",".cfi_signal_frame",".cfi_window_save",
    ".cfi_escape",".cfi_val_encoded_addr",
#endif
    ".abort",".align",".altmacro",".ascii",
    ".asciz",".attach",".balign",".bss",
    ".bundle",".byte",".comm",".data",
    ".dc",".dcb",".ds",".def", ".desc",
    ".dim","double",".eject",".else",
    ".elseif",".end",".endef","endfunc",
    ".endif",".equ",".equiv",".eqy",
    ".err",".error",".exitm",".extern",
    ".fail",".file",".fill", ".float",
    ".func",".globl",".global",".gnu",".hidden",
    ".hword",".ident",".if", ".incbin",
    ".inclue", ".int", ".internal", ".intel_syntax",".irp",
    ".irpc",".lcomm",".lflags",".line",".linkonce",
    ".list", ".ln", ".loc",".local",".macro",
    ".mri",".noaltmacro",".nolist",".nop",".nops",
    ".octa",".offset",".org",".p2align",".popsection",
    ".previous",".print",".protected",".psize",
    ".purgem",".pushsection",".quad",".reloc",
    ".rept", ".sbttl", ".scl", ".section",
    ".set", ".short", ".single", ".size",
    ".skip", ".sleb128", ".space_size", ".stabd",
    ".stabn", ".stabs", ".string", ".string8", ".string16",
    ".struct", ".subsection", ".symver", ".tag", ".text",
    ".title", ".tls", ".type", ".uleb128", ".val",".version",
    ".vtable", ".warning",".weak",".weakref",".word",
    ".zero",
};

QSet<QString> GASSyntaxer::mNonprefixedKeywords;
QSet<QString> GASSyntaxer::mPrefixedKeywords;

GASSyntaxer::GASSyntaxer(): ASMSyntaxer(),
    mSyntaxMode{SyntaxMode::ATT},
    mPrefixRegisterNames{true},
    mThisLineHasSyntaxDirective{false}
{
    if (mPrefixedKeywords.isEmpty()) {
        mPrefixedKeywords = InstructionNames;
        mPrefixedKeywords += Directives;
        mPrefixedKeywords += PrefixedRegisters;
    }
    if (mNonprefixedKeywords.isEmpty()) {
        mNonprefixedKeywords = InstructionNames;
        mNonprefixedKeywords += Directives;
        mNonprefixedKeywords += Registers;
    }
}

bool GASSyntaxer::isCommentStartChar(QChar ch)
{
    return (ch == "#");
}

GASSyntaxer::SyntaxMode GASSyntaxer::syntaxMode() const
{
    return mSyntaxMode;
}

void GASSyntaxer::setSyntaxMode(SyntaxMode newSyntaxMode)
{
    mSyntaxMode = newSyntaxMode;
}

PSyntaxer GASSyntaxer::createInstance() const
{
    auto result = std::make_shared<GASSyntaxer>();
    copySettingsTo(result.get());
    return result;
}

bool GASSyntaxer::prefixRegisterNames() const
{
    return mPrefixRegisterNames;
}

bool GASSyntaxer::isRegister(const QString &ident) const
{
    return mPrefixRegisterNames ? prefixedRegisterKeywords().contains(ident)
                                : plainRegisterKeywords().contains(ident);
}

bool GASSyntaxer::isDirective(const QString &ident)
{
    static const QStringViewHashMap<char> index = [] {
        QStringViewHashMap<char> m;
        for (const QString &key : Directives)
            m.insert(key, 0);
        return m;
    }();
    return index.contains(ident);
}

void GASSyntaxer::handleDirective(int line, const QString &directive)
{
    Q_UNUSED(line);
    //directive is already in lower case
    if (directive == ".intel_syntax") {
        mThisLineHasSyntaxDirective = true;
        mSyntaxMode = SyntaxMode::Intel;
        setPrefixRegisterNames(false);
    } else if (directive == ".att_syntax") {
        mThisLineHasSyntaxDirective = true;
        mSyntaxMode = SyntaxMode::ATT;
        setPrefixRegisterNames(true);
    }
}

void GASSyntaxer::handleIdent(int line, const QString &ident)
{
    Q_UNUSED(line);
    if (mThisLineHasSyntaxDirective) {
        if (ident == "prefix") {
            setPrefixRegisterNames(true);
        } else if (ident == "noprefix") {
            setPrefixRegisterNames(false);
        }
    }
}

void GASSyntaxer::setPrefixRegisterNames(bool prefix)
{
    if (prefix != mPrefixRegisterNames) {
        mPrefixRegisterNames = prefix;
    }
}

void GASSyntaxer::setLine(int lineNumber, const QString &newLine, size_t lineSeq)
{
    mThisLineHasSyntaxDirective = false;
    ASMSyntaxer::setLine(lineNumber, newLine, lineSeq);
}

PSyntaxState GASSyntaxer::getState() const
{
    SyntaxStateData d;
    d.hasTrailingSpaces = mHasTrailingSpaces;
    return std::make_shared<GASSyntaxState>(d, mSyntaxMode, mPrefixRegisterNames);
}

void GASSyntaxer::setState(const PSyntaxState &rangeState)
{
    auto state = std::dynamic_pointer_cast<GASSyntaxState>(rangeState);
    if (!state) {
        resetState();
        return;
    }
    ASMSyntaxer::setState(rangeState);
    mSyntaxMode = state->syntaxMode;
    mPrefixRegisterNames = state->prefixRegisterNames;
}

void GASSyntaxer::resetState()
{
    ASMSyntaxer::resetState();
    mSyntaxMode = SyntaxMode::ATT;
    mPrefixRegisterNames = true;
    mThisLineHasSyntaxDirective = false;
}

GASSyntaxer::GASSyntaxState::GASSyntaxState(const SyntaxStateData &base, SyntaxMode mode, bool prefixReg)
    : SyntaxState(base), syntaxMode(mode), prefixRegisterNames(prefixReg)
{
}

bool GASSyntaxer::GASSyntaxState::equals(const std::shared_ptr<SyntaxState> &s2) const
{
    if (!SyntaxState::equals(s2))
        return false;
    auto gasState = std::dynamic_pointer_cast<GASSyntaxState>(s2);
    return gasState && syntaxMode == gasState->syntaxMode
            && prefixRegisterNames == gasState->prefixRegisterNames;
}

QString GASSyntaxer::languageName() const
{
    return "GNU Assembly";
}

ProgrammingLanguage GASSyntaxer::language() const
{
    return ProgrammingLanguage::GNU_Assembly;
}

QSet<QString> GASSyntaxer::keywords() const
{
    if (mPrefixRegisterNames) {
        return mPrefixedKeywords;
    }
    return mNonprefixedKeywords;
}

}
