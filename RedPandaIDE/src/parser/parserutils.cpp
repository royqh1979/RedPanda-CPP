/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#include "parserutils.h"
#include "preprocessedtoken.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QGlobalStatic>
#include "../systemconsts.h"
#include <qt_utils/utils.h>
#include <qsynedit/cppidentifier.h>

QStringList cppDirectives;
QStringList javadocTags;
#ifdef ENABLE_SDCC
QSet<QString> SDCCKeywords;
QSet<QString> SDCCTypeKeywords;
#endif
QSet<QString> CppControlKeyWords;
QSet<QString> CppTypeKeywords;
QSet<QString> CKeywords;
QSet<QString> STLPointers;
QSet<QString> STLContainers;
QSet<QString> STLMaps;
QSet<QString> STLElementMethods;
QSet<QString> STLIterators;
QSet<QString> MemberOperators;
QSet<QString> IOManipulators;
QSet<QString> AutoTypes;

Q_GLOBAL_STATIC(QSet<QString>,CppHeaderExts)
Q_GLOBAL_STATIC(QSet<QString>,CppSourceExts)

void initializeParserGlobals()
{
    CppHeaderExts->insert("h");
    CppHeaderExts->insert("hpp");
    CppHeaderExts->insert("rh");
    CppHeaderExts->insert("hh");
    CppHeaderExts->insert("hxx");
    CppHeaderExts->insert("inl");
    CppHeaderExts->insert("");

    CppSourceExts->insert("c");
    CppSourceExts->insert("cpp");
    CppSourceExts->insert("cc");
    CppSourceExts->insert("cxx");
    CppSourceExts->insert("c++");
    CppSourceExts->insert("cp");

#ifdef ENABLE_SDCC
    SDCCKeywords.insert("__sfr");
    SDCCKeywords.insert("__sfr16");
    SDCCKeywords.insert("__sfr32");
    SDCCKeywords.insert("__sbit");
    SDCCKeywords.insert("__bit");
    SDCCKeywords.insert("__data");
    SDCCKeywords.insert("__near");
    SDCCKeywords.insert("__xdata");
    SDCCKeywords.insert("__far");
    SDCCKeywords.insert("__idata");
    SDCCKeywords.insert("__pdata");
    SDCCKeywords.insert("__code");
    SDCCKeywords.insert("__banked");
    SDCCKeywords.insert("__at");
    SDCCKeywords.insert("__reentrant");
    SDCCKeywords.insert("__interrupt");
    SDCCKeywords.insert("__using");
    SDCCKeywords.insert("__critical");
    SDCCKeywords.insert("__trap");
    SDCCKeywords.insert("__asm");
    SDCCKeywords.insert("__endasm");
    SDCCKeywords.insert("__naked");

    SDCCTypeKeywords.insert("__sfr");
    SDCCTypeKeywords.insert("__sfr16");
    SDCCTypeKeywords.insert("__sfr32");
    SDCCTypeKeywords.insert("__sbit");
    SDCCTypeKeywords.insert("__bit");
#endif
    // type keywords
    CppTypeKeywords.insert("auto");
    CppTypeKeywords.insert("bool");
    CppTypeKeywords.insert("char");
    CppTypeKeywords.insert("char8_t");
    CppTypeKeywords.insert("char16_t");
    CppTypeKeywords.insert("char32_t");
    CppTypeKeywords.insert("double");
    CppTypeKeywords.insert("_Complex");
    CppTypeKeywords.insert("float");
    CppTypeKeywords.insert("int");
    CppTypeKeywords.insert("long");
    CppTypeKeywords.insert("short");
    //CppTypeKeywords.insert("signed");
    //CppTypeKeywords.insert("unsigned");
    CppTypeKeywords.insert("void");
    CppTypeKeywords.insert("wchar_t");
    CppTypeKeywords.insert("signed");
    CppTypeKeywords.insert("unsigned");

    // it's part of type info


    //struct/class/union




    // nullptr is value

    //C Keywords
    CKeywords.insert("auto");
    CKeywords.insert("break");
    CKeywords.insert("case");
    CKeywords.insert("char");
    CKeywords.insert("const");
    CKeywords.insert("continue");
    CKeywords.insert("default");
    CKeywords.insert("do");
    CKeywords.insert("double");
    CKeywords.insert("else");
    CKeywords.insert("enum");
    CKeywords.insert("extern");
    CKeywords.insert("float");
    CKeywords.insert("for");
    CKeywords.insert("goto");
    CKeywords.insert("if");
    CKeywords.insert("inline");
    CKeywords.insert("int");
    CKeywords.insert("long");
    CKeywords.insert("register");
    CKeywords.insert("restrict");
    CKeywords.insert("return");
    CKeywords.insert("short");
    CKeywords.insert("signed");
    CKeywords.insert("sizeof");
    CKeywords.insert("static");
    CKeywords.insert("struct");
    CKeywords.insert("switch");
    CKeywords.insert("typedef");
    CKeywords.insert("union");
    CKeywords.insert("unsigned");
    CKeywords.insert("void");
    CKeywords.insert("volatile");
    CKeywords.insert("while");

    CppControlKeyWords.insert("for");
    CppControlKeyWords.insert("if");
    CppControlKeyWords.insert("catch");

    //STL Containers
    STLContainers.insert("std::array");
    STLContainers.insert("std::vector");
    STLContainers.insert("std::deque");
    STLContainers.insert("std::forward_list");
    STLContainers.insert("std::list");

    STLContainers.insert("std::set");
//    STLContainers.insert("std::map");
//    STLContainers.insert("std::multilist");
//    STLContainers.insert("std::multimap");

    STLContainers.insert("std::unordered_set");
//    STLContainers.insert("std::unordered_map");
    STLContainers.insert("std::unordered_multiset");
//    STLContainers.insert("std::unordered_multimap");

    STLContainers.insert("std::stack");
    STLContainers.insert("std::queue");
    STLContainers.insert("std::priority_queue");

    STLContainers.insert("std::span");

    STLMaps.insert("std::map");
    STLMaps.insert("std::multilist");
    STLMaps.insert("std::multimap");
    STLMaps.insert("std::unordered_map");
    STLMaps.insert("std::unordered_multimap");

    //STL element access methods
    STLElementMethods.insert("at");
    STLElementMethods.insert("back");
    STLElementMethods.insert("front");
    STLElementMethods.insert("top");

    //STL iterator
    STLIterators.insert("iterator");
    STLIterators.insert("const_iterator");
    STLIterators.insert("const_local_iterator");
    STLIterators.insert("local_iterator");
    STLIterators.insert("reverse_iterator");
    STLIterators.insert("const_reverse_iterator");

    //STL pointers
    STLPointers.insert("std::unique_ptr");
    STLPointers.insert("std::auto_ptr");
    STLPointers.insert("std::shared_ptr");
    STLPointers.insert("std::weak_ptr");
    //STLPointers.insert("__gnu_cxx::__normal_iterator");
//    STLPointers.insert("std::reverse_iterator");
//    STLPointers.insert("std::iterator");
//    STLPointers.insert("std::const_iterator");
//    STLPointers.insert("std::const_reverse_iterator");

    AutoTypes.insert("auto");
    AutoTypes.insert("auto &");
    AutoTypes.insert("auto &&");
    AutoTypes.insert("const auto");
    AutoTypes.insert("const auto &");

    //C/CPP preprocessor directives
    cppDirectives.append("#include");
    cppDirectives.append("#if");
    cppDirectives.append("#ifdef");
    cppDirectives.append("#ifndef");
    cppDirectives.append("#else");
    cppDirectives.append("#elif");
    cppDirectives.append("#endif");
    cppDirectives.append("#define");
    cppDirectives.append("#error");
    cppDirectives.append("#pragma");
    cppDirectives.append("#line");
    cppDirectives.append("#undef");

    // javadoc tags
    javadocTags.append("@author");
    javadocTags.append("@code");
    javadocTags.append("@docRoot");
    javadocTags.append("@deprecated");
    javadocTags.append("@exception");
    javadocTags.append("@inheritDoc");
    javadocTags.append("@link");
    javadocTags.append("@linkplain");
    javadocTags.append("@literal");
    javadocTags.append("@param");
    javadocTags.append("@return");
    javadocTags.append("@see");
    javadocTags.append("@serial");
    javadocTags.append("@serialData");
    javadocTags.append("@serialField");
    javadocTags.append("@since");
    javadocTags.append("@throws");
    javadocTags.append("@value");
    javadocTags.append("@version");

    MemberOperators.insert(".");
    MemberOperators.insert("::");
    MemberOperators.insert("->");
    MemberOperators.insert("->*");
    MemberOperators.insert(".*");

    IOManipulators.insert("std::boolalpha");
    IOManipulators.insert("std::noboolalpha");
    IOManipulators.insert("std::showbase");
    IOManipulators.insert("std::noshowbase");
    IOManipulators.insert("std::showpoint");
    IOManipulators.insert("std::noshowpoint");
    IOManipulators.insert("std::showpos");
    IOManipulators.insert("std::noshowpos");
    IOManipulators.insert("std::skipws");
    IOManipulators.insert("std::noskipws");

    IOManipulators.insert("std::uppercase");
    IOManipulators.insert("std::nouppercase");
    IOManipulators.insert("std::unitbuf");
    IOManipulators.insert("std::nounitbuf");
    IOManipulators.insert("std::left");
    IOManipulators.insert("std::right");
    IOManipulators.insert("std::internal");
    IOManipulators.insert("std::dec");
    IOManipulators.insert("std::hex");
    IOManipulators.insert("std::oct");

    IOManipulators.insert("std::fixed");
    IOManipulators.insert("std::scientific");
    IOManipulators.insert("std::hexfloat");
    IOManipulators.insert("std::defaultfloat");
    IOManipulators.insert("std::ws");
    IOManipulators.insert("std::ends");
    IOManipulators.insert("std::flush");
    IOManipulators.insert("std::endl");

}

QStringList splitQualifiedName(const QString &name)
{
    QStringList result;
    int partStart = 0;
    int parenthesisDepth = 0;
    int bracketDepth = 0;
    int braceDepth = 0;
    int templateDepth = 0;
    QChar quote;
    bool escaped = false;

    auto isNameChar = [](QChar ch) {
        return isCppIdPartChar(ch);
    };
    auto finishPart = [&](int end) {
        const QStringView part = QStringView(name).mid(partStart, end - partStart).trimmed();
        if (!part.isEmpty())
            result.append(part.toString());
    };

    for (int i = 0; i < name.length(); ++i) {
        const QChar ch = name[i];
        if (!quote.isNull()) {
            if (escaped)
                escaped = false;
            else if (ch == '\\')
                escaped = true;
            else if (ch == quote)
                quote = QChar();
            continue;
        }
        if (ch == '\'' || ch == '"') {
            quote = ch;
            continue;
        }
        if (ch == ':' && i + 1 < name.length() && name[i + 1] == ':'
                && parenthesisDepth == 0 && bracketDepth == 0
                && braceDepth == 0 && templateDepth == 0) {
            finishPart(i);
            ++i;
            partStart = i + 1;
            continue;
        }
        switch (ch.unicode()) {
        case '(':
            ++parenthesisDepth;
            continue;
        case ')':
            parenthesisDepth = qMax(0, parenthesisDepth - 1);
            continue;
        case '[':
            ++bracketDepth;
            continue;
        case ']':
            bracketDepth = qMax(0, bracketDepth - 1);
            continue;
        case '{':
            ++braceDepth;
            continue;
        case '}':
            braceDepth = qMax(0, braceDepth - 1);
            continue;
        default:
            break;
        }
        if (ch == '<') {
            int previous = i - 1;
            while (previous >= 0 && name[previous].isSpace())
                --previous;
            bool followsOperator = false;
            if (previous >= 7) {
                int start = previous - 7;
                followsOperator = QStringView(name).mid(start, 8) == QLatin1String("operator")
                        && (start == 0 || !isNameChar(name[start - 1]));
            }
            if (previous >= 0 && !followsOperator && name[previous] != '<')
                ++templateDepth;
        } else if (ch == '>' && templateDepth > 0) {
            --templateDepth;
        }
    }
    finishPart(name.length());
    return result;
}

QString getHeaderFilename(const QString &relativeTo, const QString &line,
                          const QStringList& includePaths) {
    QString result = "";

    // Handle <>
    int openTokenPos = line.indexOf('<');
    if (openTokenPos >= 0) {
        int closeTokenPos = line.indexOf('>',openTokenPos+1);
        if (closeTokenPos >=0) {
            QString fileName = line.mid(openTokenPos + 1, closeTokenPos - openTokenPos - 1);
            result = getSystemHeaderFilename(fileName, includePaths);
        }
    } else {
        // Try ""
        openTokenPos = line.indexOf('"');
        if (openTokenPos >= 0) {
            int closeTokenPos = line.indexOf('"', openTokenPos+1);
            if (closeTokenPos >= 0) {
                QString fileName = line.mid(openTokenPos + 1, closeTokenPos - openTokenPos - 1);
                result = getLocalHeaderFilename(relativeTo, fileName);
                if (result.isEmpty())
                    result = getSystemHeaderFilename(fileName, includePaths);
            }
        }
    }

    return result;
}

QString getLocalHeaderFilename(const QString &relativeTo, const QString &fileName)
{
    QFileInfo relativeFile(relativeTo);
    QDir dir = relativeFile.dir();
    // Search local directory
    if (dir.exists(fileName)) {
        return cleanPath(dir.absoluteFilePath(fileName));
    }
    return "";
}

QString getSystemHeaderFilename(const QString &fileName, const QStringList& includePaths,
                               int fromIndex)
{

    // Search compiler include directories starting at fromIndex (used by #include_next).
    for (int i = fromIndex; i < includePaths.size(); ++i) {
        const QString &path = includePaths.at(i);
        QDir dir(path);
        if (dir.exists(fileName)) {
            return cleanPath(dir.absoluteFilePath(fileName));
        }
    }
    //not found
    return "";
}

bool isSystemHeaderFile(const QString &fileName, const QSet<QString> &includePaths)
{
    if (fileName.isEmpty())
        return false;
    if (includePaths.isEmpty())
        return false;
    bool isFullName = false;

#ifdef Q_OS_WIN
    isFullName = fileName.startsWith("/") || (fileName.length()>2 && fileName[1]==':'
            && fileName[0].isLetter());
#else
    isFullName = fileName.startsWith("/");
#endif
    if (isFullName) {
        // Pure lexical directory membership check with path separator boundaries.
        const QString dirPath = QFileInfo(fileName).absolutePath();
        for (const QString &incPath : includePaths) {
            const QString prefix = incPath.endsWith(QLatin1Char('/'))
                    ? incPath : incPath + QLatin1Char('/');
            if (dirPath == incPath
                    || dirPath.startsWith(prefix, PATH_SENSITIVITY))
                return true;
        }
    } else {
        //check if it's in the include dir
        for (const QString& includePath: includePaths) {
            QDir dir(includePath);
            if (dir.exists(fileName))
                return true;
        }
    }
    return false;
}

bool isSameVirtualSignature(const PStatement &left, const PStatement &right)
{
    if (!left || !right)
        return false;
    if (left->kind == StatementKind::Destructor || right->kind == StatementKind::Destructor)
        return left->kind == StatementKind::Destructor && right->kind == StatementKind::Destructor;
    if ((left->kind != StatementKind::Function && left->kind != StatementKind::OverloadedOperator)
            || (right->kind != StatementKind::Function && right->kind != StatementKind::OverloadedOperator))
        return false;
    if (left->command != right->command)
        return false;
    const auto *leftNormal = static_cast<const Statement *>(left.get());
    const auto *rightNormal = static_cast<const Statement *>(right.get());
    if (leftNormal->normalizedArgs != rightNormal->normalizedArgs)
        return false;
    static const StatementProperty flags[] = {
        StatementProperty::Const, StatementProperty::Volatile,
        StatementProperty::LvalueReference, StatementProperty::RvalueReference
    };
    for (StatementProperty flag : flags) {
        if (left->properties.testFlag(flag) != right->properties.testFlag(flag))
            return false;
    }
    return true;
}

bool isCppKeyword(const QString &word)
{
    const CppKeyword kw = lookupCppKeyword(hashIdentifierText(word), word);
    return kw != CppKeyword::None && kw <= CppKeyword::PragmaKeyword;
}

bool isHFile(const QString& filename)
{
    if (filename.isEmpty())
        return false;
    QFileInfo fileInfo(filename);
    return CppHeaderExts->contains(fileInfo.suffix().toLower());

}

bool isCFile(const QString& filename)
{
    if (filename.isEmpty())
        return false;

    QFileInfo fileInfo(filename);
    return CppSourceExts->contains(fileInfo.suffix().toLower());
}

MemberOperatorType getOperatorType(const QString &phrase, int index)
{
    if (index>=phrase.length())
        return MemberOperatorType::Other;
    if (phrase[index] == '.')
        return MemberOperatorType::Dot;
    if (index+1>=phrase.length())
        return MemberOperatorType::Other;
    if ((phrase[index] == '-') && (phrase[index+1] == '>'))
        return MemberOperatorType::Arrow;
    if ((phrase[index] == ':') && (phrase[index+1] == ':'))
        return MemberOperatorType::DColon;
    return MemberOperatorType::Other;
}

EvalStatement::EvalStatement(
        const QString &newBaseType,
        EvalStatementKind newKind,
        const PStatement &newBaseStatement,
        const PStatement& newTypeStatement,
        const PStatement& newEffectiveTypeStatement,
        int newPointerLevel,
        const QString& newTemplateParams)
    : baseType{newBaseType},
      templateParams{newTemplateParams},
      kind{newKind},
      pointerLevel{newPointerLevel},
      baseStatement{newBaseStatement},
      typeStatement{newTypeStatement},
      effectiveTypeStatement{newEffectiveTypeStatement}
{
}

void EvalStatement::assignType(const PEvalStatement &typeStmt)
{
    Q_ASSERT(typeStmt && typeStmt->kind==EvalStatementKind::Type);
    baseType = typeStmt->baseType;
    pointerLevel = typeStmt->pointerLevel;
    effectiveTypeStatement = typeStmt->effectiveTypeStatement;
}

QStringList getOwnerExpressionAndMember(const QStringList expression, QString &memberOperator, QStringList &memberExpression)
{
    //find position of the last member operator
    int lastMemberOperatorPos = -1;
    int currentMatchingLevel = 0;
    QString matchingSignLeft;
    QString matchingSignRight;
    for (int i=0;i<expression.length();i++) {
        QString token = expression[i];
        if (currentMatchingLevel == 0) {
            if (isMemberOperator(token)) {
                lastMemberOperatorPos = i;
            } else if (token == "(") {
                matchingSignLeft = "(";
                matchingSignRight = ")";
                currentMatchingLevel++;
            } else if (token == "[") {
                matchingSignLeft = "[";
                matchingSignRight = "]";
                currentMatchingLevel++;
            } else if (token == "<") {
                matchingSignLeft = "<";
                matchingSignRight = ">";
                currentMatchingLevel++;
            }
        } else {
            if (token == matchingSignLeft) {
                currentMatchingLevel++;
            } else if (token == matchingSignRight) {
                currentMatchingLevel--;
            }
        }
    }

    QStringList ownerExpression;
    if (lastMemberOperatorPos<0) {
        memberOperator = "";
        memberExpression = expression;
    } else {
        memberOperator = expression[lastMemberOperatorPos];
        memberExpression = expression.mid(lastMemberOperatorPos+1);
        ownerExpression = expression.mid(0,lastMemberOperatorPos);
    }
    if (memberExpression.length()>1) {
        memberExpression = memberExpression.mid(memberExpression.length()-1,1);
    }
    return ownerExpression;

}

bool isMemberOperator(QString token)
{
    return MemberOperators.contains(token);
}


StatementKind getKindOfStatement(const PStatement& statement)
{
    if (!statement)
        return StatementKind::Unknown;
    if (statement->kind == StatementKind::InlineAlias)
        return StatementKind::Alias;
    if (statement->kind == StatementKind::Variable) {
        if (statement->scope == StatementScope::Local) {
            return StatementKind::LocalVariable;
        } else if (statement->scope == StatementScope::Global) {
            return StatementKind::GlobalVariable;
        } else {
            return StatementKind::Variable;
        }
    } else if (statement->kind == StatementKind::Parameter) {
        return StatementKind::LocalVariable;
    }
    return statement->kind;
}

bool isCppFile(const QString &filename)
{
    if (isCFile(filename) && !filename.endsWith(".c"))
        return true;
    return false;
}

bool isCppControlKeyword(const QString &word)
{
    return CppControlKeyWords.contains(word);
}

//static int counter=0;
//Statement::Statement()
//{
//    counter++;
//}

//Statement::~Statement()
//{
//    counter--;
//    qDebug()<<"statement deleted:"<<counter<<fullName<<kind<<extractFileName(fileName)<<line;
//}

bool ParsedFileInfo::isLineInActiveBranch(int line) const
{
    int lastI=-1;
    for(auto it=mBranchActiveByLine.begin();it!=mBranchActiveByLine.end();++it) {
        int i = it.key();
        if (line<i)
            break;
        else
            lastI = i;
    }
    return lastI<0?true:mBranchActiveByLine[lastI];
}
