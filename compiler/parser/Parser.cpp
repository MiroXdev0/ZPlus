#include "Parser.hpp"

#include <algorithm>
#include <charconv>
#include <functional>
#include <initializer_list>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace zplus::parser {

using zplus::Token;
using zplus::TokenType;

namespace {


template <typename T>
void setLocation(
    T& node,
    const Token& token
) {
    node.location =
        zplus::ast::Location(
            token.line,
            token.column,
            token.sourceFile
        );
    node.location.endLine = token.line;
    node.location.endColumn = token.column +
        static_cast<int>(token.value.size());
}

template <typename T>
void setEndLocation(T& node, const Token& token) {
    node.location.endLine = token.line;
    node.location.endColumn = token.column +
        static_cast<int>(token.value.size());
}

bool isStatementBoundary(TokenType type) {

    return
        type == TokenType::Newline ||
        type == TokenType::Semicolon ||
        type == TokenType::EndOfFile ||
        type == TokenType::End ||
        type == TokenType::Else ||
        type == TokenType::Catch ||
        type == TokenType::Stop ||
        type == TokenType::RightBrace;
}

bool isBlockTerminator(TokenType type) {

    return
        type == TokenType::End ||
        type == TokenType::Else ||
        type == TokenType::Stop ||
        type == TokenType::EndOfFile;
}

std::string blockName(TokenType type) {
    switch (type) {
        case TokenType::Fn: return "fn";
        case TokenType::If: return "if";
        case TokenType::While: return "while";
        case TokenType::For: return "for";
        case TokenType::Repeat: return "repeat";
        case TokenType::Switch: return "switch";
        case TokenType::Stop: return "stop";
        case TokenType::Try: return "try";
        case TokenType::Defer: return "defer";
        case TokenType::Struct: return "struct";
        case TokenType::Class: return "class";
        case TokenType::Enum: return "enum";
        case TokenType::Namespace: return "namespace";
        default: return zplus::tokenTypeName(type);
    }
}

std::string describeToken(const Token& token) {
    if (token.type == TokenType::EndOfFile) {
        return "end of file";
    }
    if (token.type == TokenType::Newline) {
        return "end of line";
    }
    if (!token.value.empty()) {
        return "'" + token.value + "' (" + zplus::tokenTypeName(token.type) + ")";
    }
    return zplus::tokenTypeName(token.type);
}

} // namespace


Parser::Parser(
    std::vector<Token> tokens
)
    : tokens_(std::move(tokens)) {

    if (tokens_.empty()) {
        tokens_.push_back(
            Token{
                TokenType::EndOfFile,
                "",
                1,
                1
            }
        );
    }
}


bool Parser::isAtEnd() const {
    return current().type == TokenType::EndOfFile;
}

const Token& Parser::current() const {

    if (current_ >= tokens_.size()) {
        return tokens_.back();
    }

    return tokens_[current_];
}

const Token& Parser::previous() const {

    if (current_ == 0) {
        return tokens_.front();
    }

    return tokens_[current_ - 1];
}

const Token& Parser::peek(
    std::size_t offset
) const {

    const std::size_t index =
        current_ + offset;

    if (index >= tokens_.size()) {
        return tokens_.back();
    }

    return tokens_[index];
}

bool Parser::check(
    TokenType type
) const {
    return current().type == type;
}

bool Parser::checkNext(
    TokenType type
) const {
    return peek(1).type == type;
}

bool Parser::match(
    TokenType type
) {

    if (!check(type)) {
        return false;
    }

    advance();
    return true;
}

bool Parser::matchAny(
    std::initializer_list<TokenType> types
) {

    for (TokenType type : types) {

        if (check(type)) {
            advance();
            return true;
        }
    }

    return false;
}

const Token& Parser::advance() {

    if (!isAtEnd()) {
        ++current_;
    }

    return previous();
}


void Parser::error(
    const std::string& message
) {

    errorAt(
        current(),
        message
    );
}

void Parser::errorAt(
    const Token& token,
    const std::string& message
) {

    if (!errors_.empty()) {
        const zplus::Diagnostic& previousError = errors_.back();
        if (previousError.line == static_cast<std::size_t>(token.line) &&
            previousError.column == static_cast<std::size_t>(token.column) &&
            previousError.sourceFile == token.sourceFile) {
            return;
        }
    }

    errors_.emplace_back(
        message,
        token.sourceFile,
        static_cast<std::size_t>(token.line),
        static_cast<std::size_t>(token.column),
        "E1001",
        zplus::DiagnosticCategory::Syntax
    );
}

void Parser::warning(
    const Token& token,
    const std::string& message
) {
    if (!warnings_.empty()) {
        const zplus::Diagnostic& previousWarning = warnings_.back();
        if (previousWarning.line == static_cast<std::size_t>(token.line) &&
            previousWarning.column == static_cast<std::size_t>(token.column) &&
            previousWarning.sourceFile == token.sourceFile) {
            return;
        }
    }
    warnings_.emplace_back(
        message,
        token.sourceFile,
        static_cast<std::size_t>(token.line),
        static_cast<std::size_t>(token.column),
        "W1001",
        zplus::DiagnosticCategory::Syntax
    );
}

const Token& Parser::consume(
    TokenType type,
    const std::string& message
) {

    if (check(type)) {
        return advance();
    }

    error(message + "; found " + describeToken(current()));
    return current();
}


void Parser::skipNewlines() {

    while (
        check(TokenType::Newline) ||
        check(TokenType::Semicolon)
    ) {
        advance();
    }
}

void Parser::consumeNewline() {

    if (check(TokenType::Newline)) {
        advance();
    }
}

bool Parser::matchNewline() {
    return match(TokenType::Newline);
}

void Parser::consumeOptionalSemicolon() {
    match(TokenType::Semicolon);
}


std::unique_ptr<zplus::ast::Program>
Parser::parse() {
    return parseProgram();
}


std::unique_ptr<zplus::ast::Program>
Parser::parseProgram() {

    auto program =
        std::make_unique<zplus::ast::Program>();

    if (!tokens_.empty()) {
        program->location =
            zplus::ast::Location(
                tokens_.front().line,
                tokens_.front().column,
                tokens_.front().sourceFile
            );
    }

    skipNewlines();

    while (!isAtEnd()) {

        auto statement =
            parseStatement();

        if (statement) {

            program->statements.push_back(
                std::move(statement)
            );

        } else {

            synchronizeWithProgress();
        }

        skipNewlines();
    }

    std::size_t startCount = 0;
    std::size_t explicitMainCount = 0;
    std::unordered_set<std::string> topLevelFunctionNames;
    const bool moduleSource = !tokens_.empty() &&
        tokens_.front().sourceFile.ends_with(".zh");
    std::function<void(const std::vector<zplus::ast::Stmt>&, bool, const std::string&)>
        validateScope;
    std::function<void(const zplus::ast::Statement&, bool, const std::string&)>
        validateStatement;

    std::function<std::pair<std::string, std::string>(
        const zplus::ast::Statement&)> declarationName;
    declarationName = [&](const zplus::ast::Statement& statement)
        -> std::pair<std::string, std::string> {
        if (const auto* node = dynamic_cast<const zplus::ast::FunctionDeclaration*>(&statement)) {
            return {"fn", node->name};
        }
        if (const auto* node = dynamic_cast<const zplus::ast::NamespaceDeclaration*>(&statement)) {
            return {"namespace", node->name};
        }
        if (const auto* node = dynamic_cast<const zplus::ast::ClassDeclaration*>(&statement)) {
            return {"class", node->name};
        }
        if (const auto* node = dynamic_cast<const zplus::ast::EnumDeclaration*>(&statement)) {
            return {"enum", node->name};
        }
        if (const auto* node = dynamic_cast<const zplus::ast::StructDeclaration*>(&statement)) {
            return {"struct", node->name};
        }
        if (const auto* node = dynamic_cast<const zplus::ast::VariableDeclaration*>(&statement)) {
            return {"variable", node->name};
        }
        if (const auto* node = dynamic_cast<const zplus::ast::ExportDeclaration*>(&statement)) {
            return node->declaration ? declarationName(*node->declaration)
                                     : std::pair<std::string, std::string>{};
        }
        return {};
    };

    const auto isConstrainedDeclaration = [](const zplus::ast::Statement& statement) {
        if (const auto* node = dynamic_cast<const zplus::ast::ExportDeclaration*>(&statement)) {
            return node->declaration &&
                (dynamic_cast<const zplus::ast::FunctionDeclaration*>(node->declaration.get()) ||
                 dynamic_cast<const zplus::ast::NamespaceDeclaration*>(node->declaration.get()) ||
                 dynamic_cast<const zplus::ast::ClassDeclaration*>(node->declaration.get()) ||
                 dynamic_cast<const zplus::ast::EnumDeclaration*>(node->declaration.get()) ||
                 dynamic_cast<const zplus::ast::StructDeclaration*>(node->declaration.get()));
        }
        return dynamic_cast<const zplus::ast::FunctionDeclaration*>(&statement) ||
            dynamic_cast<const zplus::ast::NamespaceDeclaration*>(&statement) ||
            dynamic_cast<const zplus::ast::ClassDeclaration*>(&statement) ||
            dynamic_cast<const zplus::ast::EnumDeclaration*>(&statement) ||
            dynamic_cast<const zplus::ast::StructDeclaration*>(&statement);
    };

    validateScope = [&](const std::vector<zplus::ast::Stmt>& statements,
                        bool declarationsAllowed,
                        const std::string& scopeName) {
        std::unordered_map<std::string, zplus::ast::Location> names;
        for (const auto& statement : statements) {
            if (!statement) continue;

            if (isConstrainedDeclaration(*statement)) {
                if (!declarationsAllowed) {
                    const auto [kind, name] = declarationName(*statement);
                    (void)name;
                    errorAt(Token{TokenType::Unknown, {}, statement->location.line,
                                  statement->location.column, statement->location.sourceFile},
                            "'" + kind + "' declarations may only appear directly inside "
                            "the program's start block or a namespace");
                    continue;
                }

                const auto [kind, name] = declarationName(*statement);
                if (!name.empty() && names.contains(name)) {
                    errorAt(Token{TokenType::Unknown, {}, statement->location.line,
                                  statement->location.column, statement->location.sourceFile},
                            "duplicate declaration '" + name + "' in " + scopeName);
                } else if (!name.empty()) {
                    names.emplace(name, statement->location);
                }
                validateStatement(*statement, true, scopeName);
                continue;
            }

            if (const auto* variable =
                    dynamic_cast<const zplus::ast::VariableDeclaration*>(statement.get())) {
                if (!variable->name.empty() && names.contains(variable->name)) {
                    errorAt(Token{TokenType::Unknown, {}, variable->location.line,
                                  variable->location.column, variable->location.sourceFile},
                            "duplicate declaration '" + variable->name + "' in " + scopeName);
                } else if (!variable->name.empty()) {
                    names.emplace(variable->name, variable->location);
                }
            }

            validateStatement(*statement, false, scopeName);
        }
    };

    validateStatement = [&](const zplus::ast::Statement& statement,
                            bool declarationAllowed,
                            const std::string& scopeName) {
        if (const auto* start =
                dynamic_cast<const zplus::ast::StartStatement*>(&statement)) {
            if (!declarationAllowed) {
                errorAt(Token{TokenType::Unknown, {}, start->location.line,
                              start->location.column, start->location.sourceFile},
                        "a program may contain only one top-level start block");
            } else {
                validateScope(start->body, true, "start block");
            }
            return;
        }

        if (const auto* node =
                dynamic_cast<const zplus::ast::FunctionDeclaration*>(&statement)) {
            validateScope(node->body, false, "function body");
            return;
        }
        if (const auto* node =
                dynamic_cast<const zplus::ast::NamespaceDeclaration*>(&statement)) {
            validateScope(node->body, true, "namespace '" + node->name + "'");
            return;
        }
        if (const auto* node =
                dynamic_cast<const zplus::ast::ClassDeclaration*>(&statement)) {
            for (const auto& method : node->methods) {
                if (method) validateScope(method->body, false, "method body");
            }
            return;
        }
        if (const auto* node =
                dynamic_cast<const zplus::ast::ExportDeclaration*>(&statement)) {
            if (node->declaration) {
                validateStatement(*node->declaration, declarationAllowed, scopeName);
            }
            return;
        }

        const auto inspectBody = [&](const std::vector<zplus::ast::Stmt>& body) {
            validateScope(body, false, scopeName);
        };
        if (const auto* blockNode =
                dynamic_cast<const zplus::ast::BlockStatement*>(&statement)) {
            inspectBody(blockNode->statements);
        } else if (const auto* ifNode =
                       dynamic_cast<const zplus::ast::IfStatement*>(&statement)) {
            inspectBody(ifNode->thenBody);
            inspectBody(ifNode->elseBody);
        } else if (const auto* whileNode =
                       dynamic_cast<const zplus::ast::WhileStatement*>(&statement)) {
            inspectBody(whileNode->body);
        } else if (const auto* forNode =
                       dynamic_cast<const zplus::ast::ForStatement*>(&statement)) {
            if (forNode->initializer) {
                validateStatement(*forNode->initializer, false, scopeName);
            }
            inspectBody(forNode->body);
        } else if (const auto* repeatNode =
                       dynamic_cast<const zplus::ast::RepeatStatement*>(&statement)) {
            inspectBody(repeatNode->body);
        } else if (const auto* switchNode =
                       dynamic_cast<const zplus::ast::SwitchStatement*>(&statement)) {
            for (const auto& branch : switchNode->cases) {
                if (branch) inspectBody(branch->body);
            }
            inspectBody(switchNode->defaultBody);
        } else if (const auto* caseNode =
                       dynamic_cast<const zplus::ast::CaseStatement*>(&statement)) {
            inspectBody(caseNode->body);
        } else if (const auto* tryNode =
                       dynamic_cast<const zplus::ast::TryStatement*>(&statement)) {
            inspectBody(tryNode->tryBody);
            inspectBody(tryNode->catchBody);
        } else if (const auto* deferNode =
                       dynamic_cast<const zplus::ast::DeferStatement*>(&statement)) {
            inspectBody(deferNode->body);
        } else if (dynamic_cast<const zplus::ast::UseDeclaration*>(&statement) ||
                   dynamic_cast<const zplus::ast::ImportDeclaration*>(&statement)) {
            if (scopeName != "module scope") {
                errorAt(Token{TokenType::Unknown, {}, statement.location.line,
                              statement.location.column, statement.location.sourceFile},
                        "module directives must remain outside the program's start block");
            }
        } else if (dynamic_cast<const zplus::ast::StartStatement*>(&statement)) {
            errorAt(Token{TokenType::Unknown, {}, statement.location.line,
                          statement.location.column, statement.location.sourceFile},
                    "a nested start block is not allowed");
        }
    };

    for (const auto& statement : program->statements) {
        if (!statement) continue;
        if (const auto* start =
                dynamic_cast<const zplus::ast::StartStatement*>(statement.get())) {
            ++startCount;
            if (startCount > 1) {
                errorAt(Token{TokenType::Unknown, {}, start->location.line,
                              start->location.column, start->location.sourceFile},
                        "a source file must contain exactly one top-level start block");
            }
            validateScope(start->body, true, "start block");
        } else if (moduleSource &&
                   (isConstrainedDeclaration(*statement) ||
                    dynamic_cast<const zplus::ast::VariableDeclaration*>(
                       statement.get()))) {
            const auto [kind, name] = declarationName(*statement);
            (void)kind;
            if (!name.empty() && !topLevelFunctionNames.insert(name).second) {
                errorAt(Token{TokenType::Unknown, {}, statement->location.line,
                             statement->location.column, statement->location.sourceFile},
                       "duplicate declaration '" + name + "' in module scope");
            }
            validateStatement(*statement, true, "module scope");
        } else if (const auto* function =
                      dynamic_cast<const zplus::ast::FunctionDeclaration*>(
                          statement.get())) {
            if (!topLevelFunctionNames.insert(function->name).second) {
                errorAt(Token{TokenType::Unknown, {}, function->location.line,
                             function->location.column, function->location.sourceFile},
                       "duplicate declaration '" + function->name +
                           "' in module scope");
            }
            if (function->name == "main") {
                ++explicitMainCount;
                if (explicitMainCount > 1) {
                   errorAt(Token{TokenType::Unknown, {}, function->location.line,
                                 function->location.column, function->location.sourceFile},
                           "multiple entry points: duplicate 'fn main' declaration");
                }
            }
            validateScope(function->body, false, "function body");
        } else if (!dynamic_cast<const zplus::ast::UseDeclaration*>(statement.get()) &&
                   !dynamic_cast<const zplus::ast::ImportDeclaration*>(statement.get())) {
            const auto [kind, name] = declarationName(*statement);
            const std::string message = isConstrainedDeclaration(*statement)
                ? "'" + kind + "' declarations must be inside the program's start block "
                  "or be a top-level function"
                : "top-level statements must be inside the program's start block";
            errorAt(Token{TokenType::Unknown, {}, statement->location.line,
                          statement->location.column, statement->location.sourceFile},
                    message);
            (void)name;
        }
    }

    if (startCount != 0 && explicitMainCount != 0) {
        const auto mainFunction = std::find_if(
            program->statements.begin(), program->statements.end(),
            [](const zplus::ast::Stmt& statement) {
                const auto* function = statement
                   ? dynamic_cast<const zplus::ast::FunctionDeclaration*>(
                         statement.get())
                   : nullptr;
                return function && function->name == "main";
            });
        if (mainFunction != program->statements.end()) {
            errorAt(Token{TokenType::Unknown, {},
                         (*mainFunction)->location.line,
                         (*mainFunction)->location.column,
                         (*mainFunction)->location.sourceFile},
                   "a program cannot contain both 'fn main()' and a top-level 'start' block");
        }
    }

    if (!moduleSource && startCount == 0 && explicitMainCount == 0) {
        errorAt(tokens_.empty() ? Token{} : tokens_.front(),
                "a source file must contain an entry point: 'fn main()' or a top-level 'start' block");
    }

    return program;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseStatement() {

    skipNewlines();

    if (isAtEnd()) {
        return nullptr;
    }

    if (check(TokenType::Identifier) &&
        (current().value == "global" ||
         current().value == "section" ||
         current().value == "align")) {
        const Token modifier = advance();
        std::optional<std::string> sectionName;
        std::size_t alignment = 1;
        if (modifier.value == "section") {
            consume(TokenType::LeftParen, "expected '(' after 'section'");
            if (!check(TokenType::String)) {
                errorAt(current(), "section name must be a string literal");
            } else {
                sectionName = advance().value;
            }
            consume(TokenType::RightParen, "expected ')' after section name");
        } else if (modifier.value == "align") {
            consume(TokenType::LeftParen, "expected '(' after 'align'");
            if (!check(TokenType::Number)) {
                errorAt(current(), "global alignment must be a positive integer");
            } else {
                const Token alignmentToken = advance();
                unsigned value = 0;
                const auto parsed = std::from_chars(
                    alignmentToken.value.data(),
                    alignmentToken.value.data() + alignmentToken.value.size(),
                    value);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != alignmentToken.value.data() +
                                      alignmentToken.value.size() ||
                    value == 0) {
                    errorAt(alignmentToken,
                            "global alignment must be a positive integer");
                } else {
                    alignment = value;
                }
            }
            consume(TokenType::RightParen, "expected ')' after alignment");
        }
        if (!check(TokenType::Let) && !check(TokenType::Const)) {
            errorAt(current(), "'" + modifier.value +
                               "' must be followed by 'let' or 'const'");
            return nullptr;
        }
        auto declaration = parseVariable(check(TokenType::Const));
        if (auto* variable =
                dynamic_cast<zplus::ast::VariableDeclaration*>(declaration.get())) {
            variable->isGlobal = true;
            variable->alignment = alignment;
            if (sectionName) variable->sectionName = *sectionName;
        }
        return declaration;
    }

    if (check(TokenType::Identifier) && current().value == "interrupt") {
        const Token marker = current();
        advance();
        std::optional<std::uint16_t> vector;
        if (match(TokenType::LeftParen)) {
            if (!check(TokenType::Number)) {
                errorAt(current(), "interrupt vector must be an integer from 0 through 255");
            } else {
                const Token vectorToken = advance();
                unsigned value = 0;
                const auto parsed = std::from_chars(
                    vectorToken.value.data(),
                    vectorToken.value.data() + vectorToken.value.size(), value);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != vectorToken.value.data() + vectorToken.value.size() ||
                    value > 255) {
                    errorAt(vectorToken,
                            "interrupt vector must be an integer from 0 through 255");
                } else {
                    vector = static_cast<std::uint16_t>(value);
                }
            }
            consume(TokenType::RightParen,
                    "expected ')' after interrupt vector");
        }
        if (!check(TokenType::Fn)) {
            errorAt(marker, "'interrupt' must be followed by a function declaration");
            return nullptr;
        }
        auto declaration = parseFunction();
        if (auto* function = dynamic_cast<zplus::ast::FunctionDeclaration*>(
                declaration.get())) {
            function->isInterrupt = true;
            function->interruptVector = vector;
        }
        return declaration;
    }

    switch (current().type) {

        case TokenType::Unsafe: {
            const Token token = advance();
            if (!match(TokenType::LeftBrace)) {
                errorAt(token, "expected '{' after 'unsafe'");
                return nullptr;
            }
            auto block = std::make_unique<zplus::ast::BlockStatement>();
            setLocation(*block, token);
            block->isUnsafe = true;
            block->statements = parseBracedBody(previous(), "unsafe");
            return block;
        }

        case TokenType::Start:
            return parseStartBlock();

        case TokenType::Let:
            return parseVariable(false);

        case TokenType::Const:
            return parseVariable(true);

        case TokenType::If:
            return parseIfStatement();

        case TokenType::While:
            return parseWhileStatement();

        case TokenType::For:
            return parseForStatement();

        case TokenType::Repeat:
            return parseRepeatStatement();

        case TokenType::Fn:
            return parseFunction();

        case TokenType::Extern: {
            const Token externToken = advance();
            std::string callingConvention = "target";
            if (match(TokenType::LeftParen)) {
                if (!check(TokenType::Identifier)) {
                    errorAt(current(),
                            "extern calling convention must be 'systemv' or 'microsoft'");
                } else {
                    const Token convention = advance();
                    if (convention.value == "systemv") {
                        callingConvention = "systemv";
                    } else if (convention.value == "microsoft") {
                        callingConvention = "microsoft";
                    } else {
                        errorAt(convention,
                                "unsupported extern calling convention '" +
                                convention.value +
                                "'; use 'systemv' or 'microsoft'");
                    }
                }
                consume(TokenType::RightParen,
                        "expected ')' after extern calling convention");
            }
            if (check(TokenType::Struct)) {
                if (!blockSyntaxStack_.empty()) {
                    errorAt(externToken,
                            "'extern struct' declarations are only allowed at module scope");
                    return nullptr;
                }
                auto declaration = parseStruct();
                if (auto* structure =
                        dynamic_cast<zplus::ast::StructDeclaration*>(declaration.get())) {
                    structure->isExtern = true;
                    structure->externalName = structure->name;
                    structure->nativeLayout = true;
                }
                return declaration;
            }
            if (check(TokenType::Let) || check(TokenType::Const)) {
                if (!blockSyntaxStack_.empty()) {
                    errorAt(externToken,
                            "'extern' globals are only allowed at module scope");
                    return nullptr;
                }
                auto declaration = parseVariable(check(TokenType::Const));
                if (auto* variable =
                        dynamic_cast<zplus::ast::VariableDeclaration*>(declaration.get())) {
                    variable->isExtern = true;
                    variable->externalName = variable->name;
                }
                return declaration;
            }
            if (!check(TokenType::Fn)) {
                errorAt(externToken, "'extern' must be followed by 'fn'");
                return nullptr;
            }
            if (!blockSyntaxStack_.empty()) {
                errorAt(externToken,
                        "'extern' function declarations are only allowed at module scope");
                while (!isAtEnd() &&
                       !check(TokenType::Semicolon) &&
                       !check(TokenType::RightBrace) &&
                       !check(TokenType::Newline)) {
                    advance();
                }
                match(TokenType::Semicolon);
                return nullptr;
            }
            parsingExternDeclaration_ = true;
            auto declaration = parseFunction();
            parsingExternDeclaration_ = false;
            if (auto* function =
                    dynamic_cast<zplus::ast::FunctionDeclaration*>(declaration.get())) {
                function->isExtern = true;
                function->callingConvention = callingConvention;
            }
            return declaration;
        }

        case TokenType::Try:
            return parseTryStatement();

        case TokenType::Defer:
            return parseDeferStatement();

        case TokenType::Throw:
            return parseThrowStatement();

        case TokenType::Return:
            return parseReturnStatement();

        case TokenType::Break:
            return parseBreakStatement();

        case TokenType::Continue:
            return parseContinueStatement();

        case TokenType::Switch:
            return parseSwitchStatement();

        case TokenType::Struct:
            return parseStruct();

        case TokenType::Class:
            return parseClass();

        case TokenType::Enum:
            return parseEnum();

        case TokenType::Namespace:
            return parseNamespace();

        case TokenType::Import:
            return parseImport();

        case TokenType::Use:
            return parseUse();

        case TokenType::Pub:
            return parsePublicDeclaration();

        case TokenType::Export:
            return parseExport();

        case TokenType::End:
            error("unexpected 'end'");
            advance();
            if (current().type != TokenType::Newline &&
                current().type != TokenType::EndOfFile) {
                errorAt(current(), "unexpected block terminator 'end " +
                    blockName(current().type) + "'");
                advance();
            }
            return nullptr;

        case TokenType::RightBrace:
            error("unexpected closing brace '}'");
            advance();
            return nullptr;

        case TokenType::Else:
            error("unexpected 'else'");
            advance();
            return nullptr;

        case TokenType::Stop:
            error("unexpected 'stop'");
            advance();
            return nullptr;

        default:
            return parseExpressionStatement();
    }
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseDeclaration() {

    return parseVariable(
        check(TokenType::Const)
    );
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseVariable(
    bool constant
) {

    const Token token =
        advance();

    auto declaration =
        std::make_unique<
            zplus::ast::VariableDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    declaration->isConst =
        constant;

    if (!check(TokenType::Identifier)) {

        error(
            "expected variable name after declaration"
        );

        return nullptr;
    }

    declaration->name = current().value;
    declaration->nameLocation = zplus::ast::Location(
        current().line, current().column, current().sourceFile);

    advance();


    if (match(TokenType::Colon)) {

        declaration->type =
            parseType();

        declaration->hasExplicitType =
            declaration->type != nullptr;
    }


    if (match(TokenType::Equal)) {

        while (match(TokenType::Newline)) {
        }

        declaration->initializer =
            parseExpression();

        if (!declaration->initializer) {
            return nullptr;
        }

    } else if (constant) {

        error(
            "constant declaration requires an initializer"
        );

        return nullptr;
    }

    consumeOptionalSemicolon();

    if (check(TokenType::Newline)) {
        advance();
    }

    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseStartBlock() {

    const Token token =
        consume(
            TokenType::Start,
            "expected 'start'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::StartStatement
        >();

    setLocation(
        *statement,
        token
    );

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->body = parseBracedBody(opening, "start");
        consumeExplicitTerminator(TokenType::Stop, "start", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    if (check(TokenType::Colon)) {
        errorAt(current(),
                "legacy entry-point syntax is no longer supported\n"
                "help: replace 'start:' with 'start {'\n"
                "help: close the block with '} stop'");
        advance();
        while (!isAtEnd() && !check(TokenType::Stop)) {
            advance();
        }
        match(TokenType::Stop);
        return nullptr;
    }

    error("expected '{' after 'start'");
    return nullptr;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseIfStatement() {

    const Token token =
        consume(
            TokenType::If,
            "expected 'if'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::IfStatement
        >();

    setLocation(
        *statement,
        token
    );

    statement->condition =
        parseCondition();

    if (!statement->condition) {
        return nullptr;
    }

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->thenBody = parseBracedBody(opening, "if", true);
        auto* currentIf = statement.get();

        while (match(TokenType::Else)) {
            currentIf->hasElse = true;
            if (match(TokenType::If)) {
                const Token elseIfToken = previous();
                auto elseIf = std::make_unique<zplus::ast::IfStatement>();
                setLocation(*elseIf, elseIfToken);
                elseIf->condition = parseCondition();
                if (!elseIf->condition) return nullptr;
                if (!match(TokenType::LeftBrace)) {
                    error("expected '{' after else-if condition");
                    return nullptr;
                }
                const Token elseIfOpening = previous();
                elseIf->thenBody = parseBracedBody(elseIfOpening, "if", true);
                setEndLocation(*elseIf, previous());
                currentIf->elseBody.push_back(std::move(elseIf));
                currentIf = static_cast<zplus::ast::IfStatement*>(
                    currentIf->elseBody.back().get());
                continue;
            }

            if (!match(TokenType::LeftBrace)) {
                error("expected '{' after 'else'");
                return nullptr;
            }
            const Token elseOpening = previous();
            currentIf->elseBody = parseBracedBody(elseOpening, "else branch");
            break;
        }

        consumeExplicitTerminator(TokenType::If, "if", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(TokenType::Colon,
        "expected '{' after if condition (or ':' for legacy syntax)");
    skipNewlines();
    statement->thenBody = parseUntil(TokenType::Else);
    if (match(TokenType::Else)) {
        statement->hasElse = true;
        consume(TokenType::Colon, "expected ':' after 'else'");
        skipNewlines();
        statement->elseBody = parseUntil(TokenType::End);
    }
    consume(TokenType::End, "expected 'end' after if");
    setEndLocation(*statement, previous());

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseWhileStatement() {

    const Token token =
        consume(
            TokenType::While,
            "expected 'while'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::WhileStatement
        >();

    setLocation(
        *statement,
        token
    );

    statement->condition =
        parseCondition();

    if (!statement->condition) {
        return nullptr;
    }

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->body = parseBracedBody(opening, "while");
        consumeExplicitTerminator(TokenType::While, "while", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(TokenType::Colon,
        "expected '{' after while condition (or ':' for legacy syntax)");
    skipNewlines();
    statement->body = parseUntil(TokenType::End);
    consume(TokenType::End, "expected 'end' after while");
    setEndLocation(*statement, previous());

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseRepeatStatement() {

    const Token token =
        consume(
            TokenType::Repeat,
            "expected 'repeat'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::RepeatStatement
        >();

    setLocation(
        *statement,
        token
    );

    consume(
        TokenType::LeftParen,
        "expected '(' after 'repeat'"
    );

    statement->count =
        parseExpression();

    if (!statement->count) {
        return nullptr;
    }

    consume(
        TokenType::RightParen,
        "expected ')' after repeat count"
    );

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->body = parseBracedBody(opening, "repeat");
        consumeExplicitTerminator(TokenType::Repeat, "repeat", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(TokenType::Colon,
        "expected '{' after repeat count (or ':' for legacy syntax)");
    skipNewlines();
    statement->body = parseUntil(TokenType::End);
    consume(TokenType::End, "expected 'end' after repeat");
    setEndLocation(*statement, previous());

    return statement;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseCondition() {

    if (match(TokenType::LeftParen)) {

        auto condition =
            parseExpression();

        consume(
            TokenType::RightParen,
            "expected ')' after condition"
        );

        return condition;
    }

    return parseExpression();
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseForStatement() {

    const Token token =
        consume(
            TokenType::For,
            "expected 'for'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::ForStatement
        >();

    setLocation(
        *statement,
        token
    );

    if (!check(TokenType::LeftParen)) {
        if (!check(TokenType::Identifier)) {
            error("expected loop variable or '(' after 'for'");
            return nullptr;
        }

        const Token variableToken = advance();
        if (!check(TokenType::Identifier) || current().value != "in") {
            error("expected 'in' after for-loop variable");
            return nullptr;
        }
        advance();

        auto first = parseExpression();
        if (!first) {
            return nullptr;
        }

        auto makeIdentifier = [](const std::string& name, const Token& source) {
            auto identifier = std::make_unique<zplus::ast::Identifier>(name);
            setLocation(*identifier, source);
            return identifier;
        };
        auto makeInternalName = [this](const char* prefix) {
            while (true) {
                const std::string candidate =
                    std::string(prefix) + std::to_string(syntheticNameCounter_++);
                bool exists = false;
                for (const Token& existing : tokens_) {
                    if (existing.type == TokenType::Identifier &&
                        existing.value == candidate) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) return candidate;
            }
        };
        auto makeDeclaration = [](const std::string& name,
                                  std::unique_ptr<zplus::ast::Expression> initializer,
                                  const Token& source) {
            auto declaration =
                std::make_unique<zplus::ast::VariableDeclaration>(name);
            setLocation(*declaration, source);
            declaration->initializer = std::move(initializer);
            return declaration;
        };
        auto makeNumber = [](const std::string& value, const Token& source) {
            auto literal = std::make_unique<zplus::ast::Literal>(
                zplus::ast::Literal::Kind::Number, value);
            literal->isNumber = true;
            setLocation(*literal, source);
            return literal;
        };
        auto makeIncrement = [&](const std::string& name) {
            return std::make_unique<zplus::ast::UnaryExpression>(
                TokenType::PlusPlus, makeIdentifier(name, variableToken), false,
                zplus::ast::Location(variableToken.line, variableToken.column,
                                     variableToken.sourceFile));
        };

        auto wrapper = std::make_unique<zplus::ast::BlockStatement>();
        setLocation(*wrapper, token);
        auto loop = std::make_unique<zplus::ast::ForStatement>();
        setLocation(*loop, token);

        if (match(TokenType::Range)) {
            auto last = parseExpression();
            if (!last) return nullptr;

            const std::string firstName = makeInternalName("__zp_range_start_");
            const std::string lastName = makeInternalName("__zp_range_end_");
            wrapper->statements.push_back(
                makeDeclaration(firstName, std::move(first), variableToken));
            wrapper->statements.push_back(
                makeDeclaration(lastName, std::move(last), variableToken));

            loop->initializer = makeDeclaration(
                variableToken.value, makeIdentifier(firstName, variableToken),
                variableToken);
            loop->condition = std::make_unique<zplus::ast::BinaryExpression>(
                makeIdentifier(variableToken.value, variableToken),
                TokenType::Less,
                makeIdentifier(lastName, variableToken),
                zplus::ast::Location(variableToken.line, variableToken.column,
                                     variableToken.sourceFile));
            loop->increment = makeIncrement(variableToken.value);
        } else {
            const std::string iterableName = makeInternalName("__zp_iterable_");
            const std::string indexName = makeInternalName("__zp_index_");
            wrapper->statements.push_back(
                makeDeclaration(iterableName, std::move(first), variableToken));

            loop->initializer = makeDeclaration(
                indexName, makeNumber("0", variableToken), variableToken);
            auto lengthCallee = std::make_unique<zplus::ast::Identifier>("length");
            setLocation(*lengthCallee, variableToken);
            auto lengthCall = std::make_unique<zplus::ast::CallExpression>(
                std::move(lengthCallee));
            setLocation(*lengthCall, variableToken);
            lengthCall->arguments.push_back(
                makeIdentifier(iterableName, variableToken));
            loop->condition = std::make_unique<zplus::ast::BinaryExpression>(
                makeIdentifier(indexName, variableToken), TokenType::Less,
                std::move(lengthCall),
                zplus::ast::Location(variableToken.line, variableToken.column,
                                     variableToken.sourceFile));
            loop->increment = std::make_unique<zplus::ast::UnaryExpression>(
                TokenType::PlusPlus, makeIdentifier(indexName, variableToken), false,
                zplus::ast::Location(variableToken.line, variableToken.column,
                                     variableToken.sourceFile));

            loop->body.push_back(makeDeclaration(
                variableToken.value,
                std::make_unique<zplus::ast::IndexExpression>(
                    makeIdentifier(iterableName, variableToken),
                    makeIdentifier(indexName, variableToken),
                    zplus::ast::Location(variableToken.line, variableToken.column,
                                         variableToken.sourceFile)),
                variableToken));
        }

        if (!match(TokenType::LeftBrace)) {
            error("expected '{' after for-in header");
            return nullptr;
        }
        const Token opening = previous();
        auto body = parseBracedBody(opening, "for");
        consumeExplicitTerminator(TokenType::For, "for", opening);
        for (auto& bodyStatement : body) {
            loop->body.push_back(std::move(bodyStatement));
        }
        wrapper->statements.push_back(std::move(loop));
        return wrapper;
    }

    consume(
        TokenType::LeftParen,
        "expected '(' after 'for'"
    );


    if (!check(TokenType::Semicolon)) {

        if (
            check(TokenType::Let) ||
            check(TokenType::Const)
        ) {

            const Token declarationToken =
                advance();

            auto declaration =
                std::make_unique<
                    zplus::ast::VariableDeclaration
                >();

            setLocation(
                *declaration,
                declarationToken
            );

            declaration->isConst =
                declarationToken.type ==
                TokenType::Const;

            if (!check(TokenType::Identifier)) {

                error(
                    "expected variable name in for initializer"
                );

                return nullptr;
            }

            declaration->name =
                current().value;

            advance();

            if (match(TokenType::Colon)) {

                declaration->type =
                    parseType();

                declaration->hasExplicitType =
                    declaration->type != nullptr;
            }

            if (match(TokenType::Equal)) {

                declaration->initializer =
                    parseExpression();

                if (!declaration->initializer) {
                    return nullptr;
                }

            } else if (declaration->isConst) {

                error(
                    "constant declaration requires an initializer"
                );

                return nullptr;
            }

            statement->initializer =
                std::move(declaration);

        } else {

            auto initializerExpression =
                parseExpression();

            if (!initializerExpression) {
                return nullptr;
            }

            auto initializer =
                std::make_unique<
                    zplus::ast::ExpressionStatement
                >();

            initializer->expression =
                std::move(initializerExpression);

            statement->initializer =
                std::move(initializer);
        }
    }

    consume(
        TokenType::Semicolon,
        "expected ';' after for initializer"
    );


    if (!check(TokenType::Semicolon)) {

        statement->condition =
            parseExpression();

        if (!statement->condition) {
            return nullptr;
        }
    }

    consume(
        TokenType::Semicolon,
        "expected ';' after for condition"
    );


    if (!check(TokenType::RightParen)) {

        statement->increment =
            parseExpression();

        if (!statement->increment) {
            return nullptr;
        }
    }

    consume(
        TokenType::RightParen,
        "expected ')' after for expression"
    );

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->body = parseBracedBody(opening, "for");
        consumeExplicitTerminator(TokenType::For, "for", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(TokenType::Colon,
        "expected '{' after for header (or ':' for legacy syntax)");
    skipNewlines();
    statement->body = parseUntil(TokenType::End);
    consume(TokenType::End, "expected 'end' after for");
    setEndLocation(*statement, previous());

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseFunction() {

    const Token token =
        consume(
            TokenType::Fn,
            "expected 'fn'"
        );

    auto function =
        std::make_unique<
            zplus::ast::FunctionDeclaration
        >();

    setLocation(
        *function,
        token
    );

    if (!check(TokenType::Identifier) && !check(TokenType::Repeat) &&
        !check(TokenType::Stop) &&
        !check(TokenType::NumberType) && !check(TokenType::BooleanType)) {

        error(
            "expected function name after 'fn'"
        );

        return nullptr;
    }

    function->name = current().value;
    function->nameLocation = zplus::ast::Location(
        current().line, current().column, current().sourceFile);

    advance();
    if (match(TokenType::As)) {
        if (!check(TokenType::String)) {
            error("external function name must be a string literal after 'as'");
        } else {
            function->externalName = advance().value;
        }
    }

    function->genericParameters = parseGenericParameters();
    function->parameters =
        parseParameters();


    bool hasColonReturnType = false;
    if (match(TokenType::Arrow)) {
        warning(previous(),
            "legacy '-> returnType' syntax is deprecated; use ': returnType'");

        function->returnType =
            parseType();

        if (!function->returnType) {
            return nullptr;
        }
    } else if (check(TokenType::Colon) &&
               (peek(1).type == TokenType::NumberType ||
                peek(1).type == TokenType::StringType ||
                peek(1).type == TokenType::CharacterType ||
                peek(1).type == TokenType::BooleanType ||
                peek(1).type == TokenType::VoidType ||
                peek(1).type == TokenType::Identifier ||
                peek(1).type == TokenType::LeftParen ||
                peek(1).type == TokenType::Fn)) {
        advance();
        function->returnType = parseType();
        if (!function->returnType) return nullptr;
        hasColonReturnType = true;
    }

    if (parsingExternDeclaration_) {
        if (function->isInterrupt) {
            error("an 'extern' function cannot be an interrupt handler");
            return nullptr;
        }
        function->isExtern = true;
        consumeOptionalSemicolon();
        return function;
    }

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        function->body = parseBracedBody(opening, "fn");
        consumeExplicitTerminator(TokenType::Fn, "fn", opening);
        setEndLocation(*function, previous());
        return function;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    if (hasColonReturnType) {
        error("a function return type written with ':' must be followed by '{'");
    }
    consume(TokenType::Colon,
        "expected '{' after function signature (or ':' for legacy syntax)");
    skipNewlines();
    function->body = parseUntil(TokenType::End);
    consume(TokenType::End, "expected 'end' after function");
    setEndLocation(*function, previous());

    return function;
}


std::vector<
    std::unique_ptr<zplus::ast::Parameter>
>
Parser::parseParameters() {

    std::vector<
        std::unique_ptr<zplus::ast::Parameter>
    > parameters;

    consume(
        TokenType::LeftParen,
        "expected '(' after function name"
    );

    skipNewlines();
    if (check(TokenType::RightParen)) {

        advance();
        return parameters;
    }

    while (!isAtEnd()) {

        skipNewlines();
        if (check(TokenType::RightParen)) {
            advance();
            return parameters;
        }

        if (!check(TokenType::Identifier)) {

            error(
                "expected parameter name"
            );

            return parameters;
        }

        const Token parameterToken =
            current();

        auto parameter =
            std::make_unique<
                zplus::ast::Parameter
            >();

        setLocation(
            *parameter,
            parameterToken
        );

        parameter->name =
            parameterToken.value;

        advance();


        if (match(TokenType::Colon)) {

            skipNewlines();

            parameter->type =
                parseType();

            if (!parameter->type) {
                return parameters;
            }
        }


        if (match(TokenType::Equal)) {

            skipNewlines();

            parameter->defaultValue =
                parseExpression();

            if (!parameter->defaultValue) {
                return parameters;
            }
        }

        parameters.push_back(
            std::move(parameter)
        );

        skipNewlines();

        if (!match(TokenType::Comma)) {
            break;
        }

        skipNewlines();

        if (check(TokenType::RightParen)) {

            error(
                "expected parameter after ','"
            );

            break;
        }
    }

    consume(
        TokenType::RightParen,
        "expected ')' after parameters"
    );

    return parameters;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseReturnStatement() {

    const Token token =
        consume(
            TokenType::Return,
            "expected 'return'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::ReturnStatement
        >();

    setLocation(
        *statement,
        token
    );

    if (
        !isStatementBoundary(
            current().type
        )
    ) {

        statement->value =
            parseExpression();

        if (!statement->value) {
            return nullptr;
        }

        statement->hasValue = true;
    }

    consumeOptionalSemicolon();

    if (check(TokenType::Newline)) {
        advance();
    }

    return statement;
}

std::unique_ptr<zplus::ast::Statement>
Parser::parseThrowStatement() {
    const Token token = advance();
    auto statement = std::make_unique<zplus::ast::ThrowStatement>();
    setLocation(*statement, token);
    if (isStatementBoundary(current().type)) {
        error("expected an expression after 'throw'");
        return nullptr;
    }
    statement->value = parseExpression();
    if (!statement->value) {
        return nullptr;
    }
    consumeOptionalSemicolon();
    if (check(TokenType::Newline)) advance();
    return statement;
}

std::unique_ptr<zplus::ast::Statement>
Parser::parseTryStatement() {
    const Token token = advance();
    auto statement = std::make_unique<zplus::ast::TryStatement>();
    setLocation(*statement, token);

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->tryBody = parseBracedBody(opening, "try", false, true);
        if (!match(TokenType::Catch)) {
            error("expected 'catch' after closing brace of 'try' block opened at line " +
                std::to_string(opening.line));
            return statement;
        }
        const bool parenthesizedCatch = match(TokenType::LeftParen);
        if (!check(TokenType::Identifier)) {
            error("expected error variable name in 'catch'");
            return nullptr;
        }
        statement->catchName = advance().value;
        if (parenthesizedCatch) {
            consume(TokenType::RightParen, "expected ')' after catch variable");
        }
        if (!match(TokenType::LeftBrace)) {
            error("expected '{' after catch clause");
            return nullptr;
        }
        const Token catchOpening = previous();
        statement->catchBody = parseBracedBody(catchOpening, "catch");
        consumeExplicitTerminator(TokenType::Try, "try", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(TokenType::Colon, "expected ':' after 'try'");
    skipNewlines();
    statement->tryBody = parseUntil(TokenType::Catch);
    if (!match(TokenType::Catch)) {
        error("expected 'catch' after 'try' block");
        return nullptr;
    }
    consume(TokenType::LeftParen, "expected '(' after 'catch'");
    if (!check(TokenType::Identifier)) {
        error("expected error variable name in 'catch'");
        return nullptr;
    }
    statement->catchName = advance().value;
    consume(TokenType::RightParen, "expected ')' after catch variable");
    consume(TokenType::Colon, "expected ':' after catch clause");
    skipNewlines();
    statement->catchBody = parseUntil(TokenType::End);
    consume(TokenType::End, "expected 'end' after 'catch' block");
    setEndLocation(*statement, previous());
    return statement;
}

std::unique_ptr<zplus::ast::Statement>
Parser::parseDeferStatement() {
    const Token token = advance();
    auto statement = std::make_unique<zplus::ast::DeferStatement>();
    setLocation(*statement, token);

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        statement->body = parseBracedBody(opening, "defer");
        consumeExplicitTerminator(TokenType::Defer, "defer", opening);
        setEndLocation(*statement, previous());
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(TokenType::Colon, "expected ':' after 'defer'");
    skipNewlines();
    statement->body = parseUntil(TokenType::End);
    consume(TokenType::End, "expected 'end' after 'defer' block");
    setEndLocation(*statement, previous());
    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseBreakStatement() {

    const Token token =
        consume(
            TokenType::Break,
            "expected 'break'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::BreakStatement
        >();

    setLocation(
        *statement,
        token
    );

    consumeOptionalSemicolon();

    if (check(TokenType::Newline)) {
        advance();
    }

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseContinueStatement() {

    const Token token =
        consume(
            TokenType::Continue,
            "expected 'continue'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::ContinueStatement
        >();

    setLocation(
        *statement,
        token
    );

    consumeOptionalSemicolon();

    if (check(TokenType::Newline)) {
        advance();
    }

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseExpressionStatement() {

    const Token token =
        current();

    auto expression =
        parseExpression();

    if (!expression) {
        return nullptr;
    }

    auto statement =
        std::make_unique<
            zplus::ast::ExpressionStatement
        >();

    setLocation(
        *statement,
        token
    );

    statement->expression =
        std::move(expression);

    consumeOptionalSemicolon();

    if (check(TokenType::Newline)) {
        advance();
    }

    return statement;
}


std::vector<
    std::unique_ptr<zplus::ast::Statement>
>
Parser::parseBlock() {

    return parseUntil(
        TokenType::End
    );
}

std::vector<
    std::unique_ptr<zplus::ast::Statement>
>
Parser::parseUntil(
    TokenType endToken
) {

    std::vector<
        std::unique_ptr<zplus::ast::Statement>
    > statements;

    blockSyntaxStack_.push_back(BlockSyntax::Legacy);
    skipNewlines();

    while (
        !isAtEnd() &&
        !check(endToken)
    ) {

        if (endToken == TokenType::Else && check(TokenType::End)) {
            break;
        }
        if (endToken == TokenType::Catch && check(TokenType::End)) {
            break;
        }

        if (
            endToken != TokenType::Else &&
            check(TokenType::Else)
        ) {
            break;
        }

        if (
            endToken != TokenType::Stop &&
            check(TokenType::Stop)
        ) {

            error(
                "unexpected 'stop'"
            );

            break;
        }

        auto statement =
            parseStatement();

        if (statement) {

            statements.push_back(
                std::move(statement)
            );

        } else {

            synchronizeWithProgress();
        }

        skipNewlines();
    }

    blockSyntaxStack_.pop_back();
    return statements;
}

void Parser::validateBlockSyntax(
    BlockSyntax syntax,
    const Token& opening
) {
    if (syntax == BlockSyntax::Legacy) {
        warning(opening,
            "legacy colon-based block syntax is deprecated; use braces and block terminators");
    }
    if (blockSyntaxStack_.empty() || blockSyntaxStack_.back() == syntax) {
        return;
    }

    const std::string syntaxName = syntax == BlockSyntax::Braced
        ? "brace-based"
        : "legacy colon-based";
    const std::string enclosingName = blockSyntaxStack_.back() == BlockSyntax::Braced
        ? "brace-based"
        : "legacy colon-based";
    errorAt(opening, "cannot mix " + syntaxName +
        " block syntax inside a " + enclosingName + " block");
}

std::vector<std::unique_ptr<zplus::ast::Statement>>
Parser::parseBracedBody(
    const Token& opening,
    const std::string& name,
    bool stopAtElse,
    bool stopAtCatch
) {
    std::vector<std::unique_ptr<zplus::ast::Statement>> statements;
    validateBlockSyntax(BlockSyntax::Braced, opening);
    blockSyntaxStack_.push_back(BlockSyntax::Braced);
    skipNewlines();

    while (!isAtEnd() && !check(TokenType::RightBrace)) {
        if ((stopAtElse && check(TokenType::Else)) ||
            (stopAtCatch && check(TokenType::Catch))) {
            break;
        }
        if (check(TokenType::End) || check(TokenType::Stop) ||
            check(TokenType::Else) || check(TokenType::Catch)) {
            errorAt(current(), "expected '}' to close '" + name +
                "' block opened at line " + std::to_string(opening.line) +
                " before " + describeToken(current()));
            break;
        }

        auto statement = parseStatement();
        if (statement) {
            statements.push_back(std::move(statement));
        } else {
            synchronizeWithProgress();
        }
        skipNewlines();
    }

    if (check(TokenType::RightBrace)) {
        advance();
        skipNewlines();
    } else {
        errorAt(current(), "expected '}' to close '" + name +
            "' block opened at line " + std::to_string(opening.line) +
            "; found " + describeToken(current()));
    }
    blockSyntaxStack_.pop_back();
    return statements;
}

void Parser::consumeExplicitTerminator(
    TokenType expected,
    const std::string& name,
    const Token& opening
) {
    const std::string expectedText = expected == TokenType::Stop
        ? "'stop'"
        : "'end " + name + "'";
    if (expected == TokenType::Stop) {
        skipNewlines();
        if (match(TokenType::Stop)) return;
        if (check(TokenType::RightBrace)) return;
        error("expected " + expectedText + " to close '" + name +
            "' block opened at line " + std::to_string(opening.line) +
            "; found " + describeToken(current()));
        return;
    }

    skipNewlines();
    if (!check(TokenType::End)) {
        return;
    }

    const Token endToken = current();
    const Token actual = peek(1);
    if (actual.type == expected) {
        advance();
        advance();
        return;
    }

    if (actual.type == TokenType::Fn || actual.type == TokenType::If ||
        actual.type == TokenType::While || actual.type == TokenType::For ||
        actual.type == TokenType::Repeat || actual.type == TokenType::Switch ||
        actual.type == TokenType::Try || actual.type == TokenType::Defer ||
        actual.type == TokenType::Struct || actual.type == TokenType::Class ||
        actual.type == TokenType::Enum || actual.type == TokenType::Namespace) {
        errorAt(actual, "block opened as '" + name + "' at line " +
            std::to_string(opening.line) + " was closed with 'end " +
            blockName(actual.type) + "'; expected " + expectedText);
        return;
    }

    errorAt(endToken, "expected " + expectedText + " after closing brace of '" +
        name + "' block opened at line " + std::to_string(opening.line) +
        "; found " + describeToken(actual));
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseExpression() {

    return parseAssignment();
}


bool Parser::isAssignmentOperator(
    TokenType type
) const {

    switch (type) {

        case TokenType::Equal:
        case TokenType::PlusEqual:
        case TokenType::MinusEqual:
        case TokenType::StarEqual:
        case TokenType::SlashEqual:
        case TokenType::PercentEqual:
        case TokenType::AndEqual:
        case TokenType::OrEqual:
        case TokenType::XorEqual:
        case TokenType::LeftShiftEqual:
        case TokenType::RightShiftEqual:
            return true;

        default:
            return false;
    }
}

std::unique_ptr<zplus::ast::Expression>
Parser::parseAssignment() {

    auto left =
        parseConditional();

    if (
        !left ||
        !isAssignmentOperator(
            current().type
        )
    ) {
        return left;
    }

    const Token operatorToken =
        advance();

    auto right =
        parseAssignment();

    if (!right) {

        errorAt(
            operatorToken,
            "expected expression after assignment operator"
        );

        return nullptr;
    }

    const auto* unaryTarget =
        dynamic_cast<zplus::ast::UnaryExpression*>(left.get());
    const bool pointerDereferenceTarget =
        unaryTarget && unaryTarget->operatorType == zplus::TokenType::Star;

    // Assignment targets are identifiers, members, indexes, or pointer dereferences.
    if (
        !zplus::ast::isIdentifier(
            left.get()
        ) &&
        dynamic_cast<
            zplus::ast::MemberExpression*
        >(left.get()) == nullptr &&
        dynamic_cast<
            zplus::ast::IndexExpression*
        >(left.get()) == nullptr
        && !pointerDereferenceTarget
    ) {

        errorAt(
            operatorToken,
            "invalid assignment target"
        );

        return nullptr;
    }

    auto assignment =
        std::make_unique<
            zplus::ast::AssignmentExpression
        >();

    setLocation(
        *assignment,
        operatorToken
    );

    assignment->target =
        std::move(left);

    assignment->operatorType =
        operatorToken.type;

    assignment->value =
        std::move(right);

    return assignment;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseConditional() {

    auto condition =
        parseLogicalOr();

    if (!condition) {
        return nullptr;
    }

    if (!match(TokenType::Question)) {
        return condition;
    }

    const Token questionToken =
        previous();

    auto thenExpression =
        parseExpression();

    if (!thenExpression) {
        return nullptr;
    }

    consume(
        TokenType::Colon,
        "expected ':' in conditional expression"
    );

    auto elseExpression =
        parseConditional();

    if (!elseExpression) {
        return nullptr;
    }

    auto expression =
        std::make_unique<
            zplus::ast::ConditionalExpression
        >();

    setLocation(
        *expression,
        questionToken
    );

    expression->condition =
        std::move(condition);

    expression->thenExpression =
        std::move(thenExpression);

    expression->elseExpression =
        std::move(elseExpression);

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseLogicalOr() {

    auto expression =
        parseLogicalAnd();

    while (
        check(TokenType::OrOr) ||
        check(TokenType::Or)
    ) {

        const Token token =
            advance();

        auto right =
            parseLogicalAnd();

        if (!right) {
            errorAt(
                token,
                "expected expression after logical OR"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->location.spanStartLine = expression->location.spanStartLine;
        binary->location.spanStartColumn = expression->location.spanStartColumn;
        binary->location.sourceFile = expression->location.sourceFile;
        binary->location.endLine = right->location.endLine;
        binary->location.endColumn = right->location.endColumn;

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseLogicalAnd() {

    auto expression =
        parseBitwiseOr();

    while (
        check(TokenType::AndAnd) ||
        check(TokenType::And)
    ) {

        const Token token =
            advance();

        auto right =
            parseBitwiseOr();

        if (!right) {
            errorAt(
                token,
                "expected expression after logical AND"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseBitwiseOr() {

    auto expression =
        parseBitwiseXor();

    while (check(TokenType::BitOr)) {

        const Token token =
            advance();

        auto right =
            parseBitwiseXor();

        if (!right) {
            errorAt(
                token,
                "expected expression after '|'" 
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseBitwiseXor() {

    auto expression =
        parseBitwiseAnd();

    while (check(TokenType::BitXor)) {

        const Token token =
            advance();

        auto right =
            parseBitwiseAnd();

        if (!right) {
            errorAt(
                token,
                "expected expression after '^'"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseBitwiseAnd() {

    auto expression =
        parseEquality();

    while (check(TokenType::BitAnd)) {

        const Token token =
            advance();

        auto right =
            parseEquality();

        if (!right) {
            errorAt(
                token,
                "expected expression after '&'"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseEquality() {

    auto expression =
        parseComparison();

    while (
        check(TokenType::EqualEqual) ||
        check(TokenType::NotEqual)
    ) {

        const Token token =
            advance();

        auto right =
            parseComparison();

        if (!right) {
            errorAt(
                token,
                "expected expression after equality operator"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseComparison() {

    auto expression =
        parseShift();

    while (
        check(TokenType::Less) ||
        check(TokenType::LessEqual) ||
        check(TokenType::Greater) ||
        check(TokenType::GreaterEqual) ||
        check(TokenType::Is)
    ) {

        const Token token =
            advance();

        auto right =
            parseShift();

        if (!right) {
            errorAt(
                token,
                "expected expression after comparison operator"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseShift() {

    auto expression =
        parseTerm();

    while (
        check(TokenType::LeftShift) ||
        check(TokenType::RightShift)
    ) {

        const Token token =
            advance();

        auto right =
            parseTerm();

        if (!right) {
            errorAt(
                token,
                "expected expression after shift operator"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseTerm() {

    auto expression =
        parseFactor();

    while (
        check(TokenType::Plus) ||
        check(TokenType::Minus)
    ) {

        const Token token =
            advance();

        auto right =
            parseFactor();

        if (!right) {
            errorAt(
                token,
                "expected expression after operator"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseFactor() {

    auto expression =
        parseUnary();

    while (
        check(TokenType::Star) ||
        check(TokenType::Slash) ||
        check(TokenType::Percent)
    ) {

        const Token token =
            advance();

        auto right =
            parseUnary();

        if (!right) {
            errorAt(
                token,
                "expected expression after operator"
            );
            return nullptr;
        }

        auto binary =
            std::make_unique<
                zplus::ast::BinaryExpression
            >();

        setLocation(
            *binary,
            token
        );

        binary->location.spanStartLine = expression->location.spanStartLine;
        binary->location.spanStartColumn = expression->location.spanStartColumn;
        binary->location.sourceFile = expression->location.sourceFile;
        binary->location.endLine = right->location.endLine;
        binary->location.endColumn = right->location.endColumn;

        binary->left =
            std::move(expression);

        binary->operatorType =
            token.type;

        binary->right =
            std::move(right);

        expression =
            std::move(binary);
    }

    return expression;
}


bool Parser::isUnaryOperator(
    TokenType type
) const {

    switch (type) {

        case TokenType::Plus:
        case TokenType::Minus:
        case TokenType::Exclamation:
        case TokenType::Not:
        case TokenType::BitNot:
        case TokenType::BitAnd:
        case TokenType::Star:
        case TokenType::PlusPlus:
        case TokenType::MinusMinus:
            return true;

        default:
            return false;
    }
}

std::unique_ptr<zplus::ast::Expression>
Parser::parseUnary() {

    if (!isUnaryOperator(current().type)) {
        return parsePostfix();
    }

    const Token token =
        advance();

    auto expression =
        std::make_unique<
            zplus::ast::UnaryExpression
        >();

    setLocation(
        *expression,
        token
    );

    expression->operatorType =
        token.type;

    expression->prefix = true;

    expression->operand =
        parseUnary();

    if (!expression->operand) {
        errorAt(
            token,
            "expected expression after unary operator"
        );

        return nullptr;
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parsePostfix() {

    auto expression =
        parsePrimary();

    if (!expression) {
        return nullptr;
    }

    while (!isAtEnd()) {

        if (check(TokenType::Less) && looksLikeGenericCall()) {
            std::vector<std::unique_ptr<zplus::ast::Type>> typeArguments =
                parseTypeArguments();
            if (!check(TokenType::LeftParen)) {
                error("expected '(' after generic type arguments");
                return nullptr;
            }
            auto call = parseCall(std::move(expression));
            if (auto* callExpression =
                    dynamic_cast<zplus::ast::CallExpression*>(call.get())) {
                callExpression->explicitTypeArguments =
                    std::move(typeArguments);
            }
            expression = std::move(call);
            continue;
        }


        if (check(TokenType::LeftParen)) {

            expression =
                parseCall(
                    std::move(expression)
                );

            continue;
        }


        if (check(TokenType::LeftBracket)) {

            expression =
                parseIndex(
                    std::move(expression)
                );

            continue;
        }


        if (check(TokenType::Dot)) {

            expression =
                parseMember(
                    std::move(expression)
                );

            continue;
        }


        if (check(TokenType::Arrow)) {

            const Token arrow =
                advance();

            if (!check(TokenType::Identifier) && !check(TokenType::Repeat) &&
                !check(TokenType::NumberType) && !check(TokenType::BooleanType)) {

                errorAt(
                    arrow,
                    "expected member name after '->'"
                );

                return nullptr;
            }

            auto member =
                std::make_unique<
                    zplus::ast::MemberExpression
                >();

            setLocation(
                *member,
                arrow
            );

            member->object =
                std::move(expression);

            member->member =
                current().value;

            member->pointerAccess =
                true;

            advance();

            expression =
                std::move(member);

            continue;
        }


        if (
            check(TokenType::PlusPlus) ||
            check(TokenType::MinusMinus)
        ) {

            const Token token =
                advance();

            auto unary =
                std::make_unique<
                    zplus::ast::UnaryExpression
                >();

            setLocation(
                *unary,
                token
            );

            unary->operatorType =
                token.type;

            unary->operand =
                std::move(expression);

            unary->prefix =
                false;

            expression =
                std::move(unary);

            continue;
        }

        break;
    }

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseCall(
    std::unique_ptr<zplus::ast::Expression> callee
) {

    const zplus::ast::Location calleeLocation = callee
        ? callee->location
        : zplus::ast::Location{};

    const Token token =
        consume(
            TokenType::LeftParen,
            "expected '('"
        );

    auto expression =
        std::make_unique<
            zplus::ast::CallExpression
        >();

    setLocation(
        *expression,
        token
    );

    expression->callee =
        std::move(callee);

    expression->arguments =
        parseArguments();

    expression->location.spanStartLine = calleeLocation.spanStartLine;
    expression->location.spanStartColumn = calleeLocation.spanStartColumn;
    expression->location.sourceFile = calleeLocation.sourceFile;
    if (!tokens_.empty()) {
        const Token& end = previous();
        expression->location.endLine = end.line;
        expression->location.endColumn = end.column +
            static_cast<int>(end.value.size());
    }

    return expression;
}


std::vector<
    std::unique_ptr<zplus::ast::Expression>
>
Parser::parseArguments() {

    std::vector<
        std::unique_ptr<zplus::ast::Expression>
    > arguments;

    skipNewlines();
    if (check(TokenType::RightParen)) {

        advance();
        return arguments;
    }

    while (!isAtEnd()) {

        skipNewlines();
        if (check(TokenType::RightParen)) {
            advance();
            return arguments;
        }

        auto argument =
            parseExpression();

        if (!argument) {
            return arguments;
        }

        arguments.push_back(
            std::move(argument)
        );

        skipNewlines();

        if (!match(TokenType::Comma)) {
            break;
        }

        skipNewlines();

        if (check(TokenType::RightParen)) {

            error(
                "expected expression after ','"
            );

            break;
        }
    }

    consume(
        TokenType::RightParen,
        "expected ')' after arguments"
    );

    return arguments;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseIndex(
    std::unique_ptr<zplus::ast::Expression> object
) {

    const zplus::ast::Location objectLocation = object
        ? object->location
        : zplus::ast::Location{};

    const Token token =
        consume(
            TokenType::LeftBracket,
            "expected '['"
        );

    auto expression =
        std::make_unique<
            zplus::ast::IndexExpression
        >();

    setLocation(
        *expression,
        token
    );

    expression->object =
        std::move(object);

    expression->index =
        parseExpression();

    if (!expression->index) {
        return nullptr;
    }

    consume(
        TokenType::RightBracket,
        "expected ']' after index"
    );

    expression->location.spanStartLine = objectLocation.spanStartLine;
    expression->location.spanStartColumn = objectLocation.spanStartColumn;
    expression->location.sourceFile = objectLocation.sourceFile;
    const Token& end = previous();
    expression->location.endLine = end.line;
    expression->location.endColumn = end.column +
        static_cast<int>(end.value.size());

    return expression;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parseMember(
    std::unique_ptr<zplus::ast::Expression> object
) {

    const Token token =
        consume(
            TokenType::Dot,
            "expected '.'"
        );

    auto expression =
        std::make_unique<
            zplus::ast::MemberExpression
        >();

    setLocation(
        *expression,
        token
    );

    expression->object =
        std::move(object);

    if (!check(TokenType::Identifier) && !check(TokenType::Repeat) &&
        !check(TokenType::Stop) && !check(TokenType::NumberType) &&
        !check(TokenType::BooleanType)) {

        error(
            "expected member name after '.'"
        );

        return nullptr;
    }

    expression->member =
        current().value;
    expression->memberLocation = zplus::ast::Location(
        current().line, current().column, current().sourceFile);

    advance();

    return expression;
}


std::unique_ptr<zplus::ast::LambdaExpression>
Parser::parseLambda() {
    const Token token = consume(TokenType::Fn, "expected 'fn'");
    auto lambda = std::make_unique<zplus::ast::LambdaExpression>(
        zplus::ast::Location(token.line, token.column, token.sourceFile));

    lambda->parameters = parseParameters();

    if (match(TokenType::Arrow)) {
        lambda->returnType = parseType();
    } else if (check(TokenType::Colon) &&
               (peek(1).type == TokenType::NumberType ||
                peek(1).type == TokenType::StringType ||
                peek(1).type == TokenType::CharacterType ||
                peek(1).type == TokenType::BooleanType ||
                peek(1).type == TokenType::VoidType ||
                peek(1).type == TokenType::Identifier ||
                peek(1).type == TokenType::Fn)) {
        advance();
        lambda->returnType = parseType();
    }

    if (!match(TokenType::LeftBrace)) {
        error("expected '{' after lambda signature");
        return nullptr;
    }
    const Token opening = previous();
    lambda->body = parseBracedBody(opening, "lambda");
    consumeExplicitTerminator(TokenType::Fn, "fn", opening);
    return lambda;
}


std::unique_ptr<zplus::ast::Expression>
Parser::parsePrimary() {

    const Token token =
        current();

    if (check(TokenType::Fn)) {
        return parseLambda();
    }


    if (match(TokenType::Number)) {

        auto literal =
            std::make_unique<
                zplus::ast::Literal
            >();

        setLocation(
            *literal,
            token
        );

        literal->kind =
            zplus::ast::Literal::Kind::Number;

        literal->value =
            token.value;

        literal->isNumber =
            true;

        return literal;
    }


    if (match(TokenType::String)) {

        auto literal =
            std::make_unique<
                zplus::ast::Literal
            >();

        setLocation(
            *literal,
            token
        );

        literal->kind =
            zplus::ast::Literal::Kind::String;

        literal->value =
            token.value;

        return literal;
    }


    if (match(TokenType::Character)) {

        auto literal =
            std::make_unique<
                zplus::ast::Literal
            >();

        setLocation(
            *literal,
            token
        );

        literal->kind =
            zplus::ast::Literal::Kind::Character;

        literal->value =
            token.value;

        return literal;
    }


    if (match(TokenType::True)) {

        auto literal =
            std::make_unique<
                zplus::ast::Literal
            >();

        setLocation(
            *literal,
            token
        );

        literal->kind =
            zplus::ast::Literal::Kind::Boolean;

        literal->value =
            "true";

        return literal;
    }


    if (match(TokenType::False)) {

        auto literal =
            std::make_unique<
                zplus::ast::Literal
            >();

        setLocation(
            *literal,
            token
        );

        literal->kind =
            zplus::ast::Literal::Kind::Boolean;

        literal->value =
            "false";

        return literal;
    }


    if (match(TokenType::Null)) {

        auto literal =
            std::make_unique<
                zplus::ast::Literal
            >();

        setLocation(
            *literal,
            token
        );

        literal->kind =
            zplus::ast::Literal::Kind::Null;

        literal->value =
            "null";

        return literal;
    }


    if (match(TokenType::This)) {
        auto identifier =
            std::make_unique<zplus::ast::Identifier>();
        setLocation(*identifier, token);
        identifier->name = "this";
        return identifier;
    }

    if ((check(TokenType::StringType) || check(TokenType::NumberType)) &&
        peek(1).type == TokenType::LeftParen) {
        advance();
        auto identifier = std::make_unique<zplus::ast::Identifier>();
        setLocation(*identifier, token);
        identifier->name = token.value;
        if (identifier->name.empty()) {
            identifier->name = token.type == TokenType::NumberType
                ? "number"
                : "string";
        }
        return identifier;
    }

    if (match(TokenType::Identifier)) {

        auto identifier =
            std::make_unique<
                zplus::ast::Identifier
            >();

        setLocation(
            *identifier,
            token
        );

        identifier->name =
            token.value;

        return identifier;
    }


    if (
        match(TokenType::Say) ||
        match(TokenType::Printz)
    ) {

        auto identifier =
            std::make_unique<
                zplus::ast::Identifier
            >();

        setLocation(
            *identifier,
            token
        );

        identifier->name =
            token.value;

        return identifier;
    }


    if (match(TokenType::LeftParen)) {
        const Token opening = previous();
        if (check(TokenType::RightParen)) {
            errorAt(current(), "empty tuple expressions are not supported");
            advance();
            return nullptr;
        }
        auto first = parseExpression();
        if (!first) return nullptr;
        if (!match(TokenType::Comma)) {
            consume(TokenType::RightParen, "expected ')' after expression");
            return first;
        }

        auto tuple = std::make_unique<zplus::ast::TupleExpression>();
        setLocation(*tuple, opening);
        tuple->elements.push_back(std::move(first));
        while (!isAtEnd() && !check(TokenType::RightParen)) {
            auto element = parseExpression();
            if (!element) return nullptr;
            tuple->elements.push_back(std::move(element));
            if (!match(TokenType::Comma)) break;
        }
        consume(TokenType::RightParen, "expected ')' after tuple expression");
        if (tuple->elements.size() < 2) {
            errorAt(opening, "tuple expressions require at least two elements");
            return nullptr;
        }
        return tuple;
    }


    if (match(TokenType::LeftBracket)) {

        auto array =
            std::make_unique<
                zplus::ast::ArrayExpression
            >();

        setLocation(
            *array,
            token
        );

        if (check(TokenType::RightBracket)) {

            advance();
            return array;
        }

        while (!isAtEnd()) {

            auto element =
                parseExpression();

            if (!element) {
                return nullptr;
            }

            array->elements.push_back(
                std::move(element)
            );

            if (!match(TokenType::Comma)) {
                break;
            }

            if (check(TokenType::RightBracket)) {
                break;
            }
        }

        consume(
            TokenType::RightBracket,
            "expected ']' after array"
        );

        return array;
    }

    error(
        "expected expression; found " + describeToken(token)
    );

    return nullptr;
}


bool Parser::isTypeStart() const {

    return isTypeToken(
        current().type
    );
}

bool Parser::isTypeToken(
    TokenType type
) const {

    switch (type) {

        case TokenType::NumberType:
        case TokenType::StringType:
        case TokenType::CharacterType:
        case TokenType::BooleanType:
        case TokenType::VoidType:
        case TokenType::Identifier:
        case TokenType::LeftParen:
        case TokenType::Star:
            return true;

        default:
            return false;
    }
}

std::unique_ptr<zplus::ast::Type>
Parser::parseType() {

    if (match(TokenType::Star)) {
        const Token pointerToken = previous();
        auto elementType = parseType();
        if (!elementType) return nullptr;
        auto pointerType = std::make_unique<zplus::ast::Type>(
            zplus::ast::Type::Kind::Pointer,
            zplus::ast::Location{
                pointerToken.line,
                pointerToken.column,
                pointerToken.sourceFile});
        pointerType->elementType = std::move(elementType);
        return pointerType;
    }

    const Token token =
        current();

    std::unique_ptr<zplus::ast::Type> type;

    switch (token.type) {

        case TokenType::LeftParen: {
            advance();
            auto first = parseType();
            if (!first) return nullptr;
            if (!match(TokenType::Comma)) {
                consume(TokenType::RightParen,
                        "expected ')' after parenthesized type");
                type = std::move(first);
                break;
            }
            type = std::make_unique<zplus::ast::Type>(
                zplus::ast::Type::Kind::Tuple,
                zplus::ast::Location{token.line, token.column, token.sourceFile});
            type->arguments.push_back(std::move(first));
            do {
                auto element = parseType();
                if (!element) return nullptr;
                type->arguments.push_back(std::move(element));
            } while (match(TokenType::Comma));
            consume(TokenType::RightParen, "expected ')' after tuple type");
            if (type->arguments.size() < 2) {
                errorAt(token, "tuple types require at least two elements");
                return nullptr;
            }
            break;
        }

        case TokenType::Fn: {
            advance();
            auto functionType =
                std::make_unique<zplus::ast::Type>(
                    zplus::ast::Type::Kind::Function,
                    zplus::ast::Location{token.line, token.column, token.sourceFile});
            consume(TokenType::LeftParen, "expected '(' after 'fn' in function type");
            if (!check(TokenType::RightParen)) {
                do {
                    auto parameter = parseType();
                    if (!parameter) return nullptr;
                    functionType->parameters.push_back(std::move(parameter));
                } while (match(TokenType::Comma));
            }
            consume(TokenType::RightParen, "expected ')' after function type parameters");
            consume(TokenType::Colon, "expected ':' and a return type in function type");
            functionType->returnType = parseType();
            if (!functionType->returnType) return nullptr;
            functionType->location.sourceFile = token.sourceFile;
            type = std::move(functionType);
            break;
        }

        case TokenType::NumberType:

            type =
                std::make_unique<
                    zplus::ast::Type
                >(
                    zplus::ast::Type::Kind::Number,
                    zplus::ast::Location{
                        token.line,
                        token.column
                    }
                );

            type->name =
                "number";

            advance();
            break;

        case TokenType::StringType:

            type =
                std::make_unique<
                    zplus::ast::Type
                >(
                    zplus::ast::Type::Kind::String,
                    zplus::ast::Location{
                        token.line,
                        token.column
                    }
                );

            type->name =
                "string";

            advance();
            break;

        case TokenType::CharacterType:

            type =
                std::make_unique<
                    zplus::ast::Type
                >(
                    zplus::ast::Type::Kind::Character,
                    zplus::ast::Location{
                        token.line,
                        token.column
                    }
                );

            type->name =
                "char";

            advance();
            break;

        case TokenType::BooleanType:

            type =
                std::make_unique<
                    zplus::ast::Type
                >(
                    zplus::ast::Type::Kind::Boolean,
                    zplus::ast::Location{
                        token.line,
                        token.column
                    }
                );

            type->name =
                "boolean";

            advance();
            break;

        case TokenType::VoidType:

            type =
                std::make_unique<
                    zplus::ast::Type
                >(
                    zplus::ast::Type::Kind::Void,
                    zplus::ast::Location{
                        token.line,
                        token.column
                    }
                );

            type->name =
                "void";

            advance();
            break;

        case TokenType::Identifier:

            type =
                std::make_unique<
                    zplus::ast::Type
                >(
                    token.value,
                    zplus::ast::Location{
                        token.line,
                        token.column
                    }
                );

            advance();
            if (match(TokenType::Less)) {
                do {
                    auto argument = parseType();
                    if (!argument) return nullptr;
                    type->arguments.push_back(std::move(argument));
                } while (match(TokenType::Comma));
                consumeGenericGreater("expected '>' after generic type arguments");
            }
            break;

        default:

            error(
                "expected type"
            );

            return nullptr;
    }

    type->location.sourceFile = token.sourceFile;


    std::vector<std::optional<std::size_t>> arraySuffixes;
    while (check(TokenType::LeftBracket)) {
        advance();
        std::optional<std::size_t> fixedLength;
        if (check(TokenType::Number)) {
            const Token length = current();
            advance();
            try {
                const unsigned long long parsed = std::stoull(length.value);
                if (parsed > std::numeric_limits<std::size_t>::max()) {
                    errorAt(length, "fixed array length is outside the supported range");
                } else {
                    fixedLength = static_cast<std::size_t>(parsed);
                }
            } catch (...) {
                errorAt(length, "fixed array length must be a nonnegative integer");
            }
        }
        consume(TokenType::RightBracket,
                "expected ']' in array type; fixed arrays use [length]");

        arraySuffixes.push_back(fixedLength);
    }
    for (auto suffix = arraySuffixes.rbegin();
         suffix != arraySuffixes.rend(); ++suffix) {
        auto arrayType =
            std::make_unique<
                zplus::ast::Type
            >(
                zplus::ast::Type::Kind::Array,
                type->location
            );

        arrayType->elementType =
            std::move(type);
        arrayType->fixedArrayLength = *suffix;

        type = std::move(arrayType);
    }


    if (match(TokenType::Question)) {
        auto optionalType =
            std::make_unique<zplus::ast::Type>(
                zplus::ast::Type::Kind::Optional,
                type->location);
        optionalType->elementType = std::move(type);
        type = std::move(optionalType);
    }


    while (match(TokenType::Star)) {

        auto pointerType =
            std::make_unique<
                zplus::ast::Type
            >(
                zplus::ast::Type::Kind::Pointer,
                type->location
            );

        pointerType->elementType =
            std::move(type);

        type = std::move(pointerType);
    }

    return type;
}

std::vector<zplus::ast::GenericParameter>
Parser::parseGenericParameters() {
    std::vector<zplus::ast::GenericParameter> parameters;
    if (!match(TokenType::Less)) return parameters;

    do {
        if (!check(TokenType::Identifier)) {
            error("expected a type parameter name");
            return parameters;
        }
        zplus::ast::GenericParameter parameter;
        parameter.name = current().value;
        parameter.location = {
            current().line,
            current().column,
            current().sourceFile
        };
        advance();
        if (match(TokenType::Colon)) {
            do {
                if (check(TokenType::NumberType)) {
                    parameter.constraints.push_back("number");
                    advance();
                } else if (check(TokenType::Identifier)) {
                    parameter.constraints.push_back(current().value);
                    advance();
                } else {
                    error("expected a generic constraint after ':' or '&'");
                    return parameters;
                }
            } while (match(TokenType::BitAnd));
        }
        parameters.push_back(std::move(parameter));
    } while (match(TokenType::Comma));

    consumeGenericGreater("expected '>' after generic parameter list");
    return parameters;
}

std::vector<std::unique_ptr<zplus::ast::Type>>
Parser::parseTypeArguments() {
    std::vector<std::unique_ptr<zplus::ast::Type>> arguments;
    consume(TokenType::Less, "expected '<'");
    do {
        auto argument = parseType();
        if (!argument) return arguments;
        arguments.push_back(std::move(argument));
    } while (match(TokenType::Comma));
    consumeGenericGreater("expected '>' after generic type arguments");
    return arguments;
}

const zplus::Token& Parser::consumeGenericGreater(
    const std::string& message
) {
    if (check(TokenType::Greater)) return advance();
    if (check(TokenType::RightShift)) {
        zplus::Token second = current();
        second.type = TokenType::Greater;
        second.value = ">";
        ++second.column;
        tokens_[current_].type = TokenType::Greater;
        tokens_[current_].value = ">";
        tokens_.insert(tokens_.begin() + static_cast<std::ptrdiff_t>(current_ + 1),
                       std::move(second));
        return advance();
    }
    return consume(TokenType::Greater, message);
}

bool Parser::looksLikeGenericCall() const {
    if (!check(TokenType::Less)) return false;
    std::size_t depth = 0;
    for (std::size_t index = current_; index < tokens_.size(); ++index) {
        const TokenType token = tokens_[index].type;
        if (token == TokenType::Less) {
            ++depth;
        } else if (token == TokenType::Greater) {
            if (depth == 0) return false;
            if (--depth == 0) {
                return index + 1 < tokens_.size() &&
                    tokens_[index + 1].type == TokenType::LeftParen;
            }
        } else if (token == TokenType::RightShift) {
            if (depth < 2) return false;
            depth -= 2;
            if (depth == 0) {
                return index + 1 < tokens_.size() &&
                    tokens_[index + 1].type == TokenType::LeftParen;
            }
        } else if (token == TokenType::EndOfFile ||
                   token == TokenType::Newline ||
                   token == TokenType::Semicolon) {
            return false;
        }
    }
    return false;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseSwitchStatement() {

    const Token token =
        consume(
            TokenType::Switch,
            "expected 'switch'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::SwitchStatement
        >();

    setLocation(
        *statement,
        token
    );

    if (match(TokenType::LeftParen)) {

        statement->expression =
            parseExpression();

        consume(
            TokenType::RightParen,
            "expected ')' after switch expression"
        );

    } else {

        statement->expression =
            parseExpression();
    }

    if (!statement->expression) {
        return nullptr;
    }

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        validateBlockSyntax(BlockSyntax::Braced, opening);
        blockSyntaxStack_.push_back(BlockSyntax::Braced);
        skipNewlines();
        while (!isAtEnd() && !check(TokenType::RightBrace)) {
            if (match(TokenType::Case)) {
                const Token caseToken = previous();
                auto caseNode = std::make_unique<zplus::ast::CaseStatement>();
                setLocation(*caseNode, caseToken);
                caseNode->value = parseExpression();
                if (!caseNode->value) {
                    synchronizeWithProgress();
                    continue;
                }
                if (!match(TokenType::LeftBrace)) {
                    error("expected '{' after switch case value");
                    synchronizeWithProgress();
                    continue;
                }
                const Token caseOpening = previous();
                caseNode->body = parseBracedBody(caseOpening, "case");
                statement->cases.push_back(std::move(caseNode));
            } else if (match(TokenType::Default)) {
                if (statement->hasDefault) {
                    errorAt(previous(), "duplicate default clause in switch");
                }
                statement->hasDefault = true;
                if (!match(TokenType::LeftBrace)) {
                    error("expected '{' after 'default'");
                    synchronizeWithProgress();
                    continue;
                }
                const Token defaultOpening = previous();
                statement->defaultBody = parseBracedBody(defaultOpening, "default");
            } else {
                error("expected 'case', 'default', or '}' in switch");
                synchronizeWithProgress();
            }
            skipNewlines();
        }
        if (match(TokenType::RightBrace)) {
            blockSyntaxStack_.pop_back();
            consumeExplicitTerminator(TokenType::Switch, "switch", opening);
        } else {
            blockSyntaxStack_.pop_back();
            errorAt(current(), "expected '}' to close 'switch' block opened at line " +
                std::to_string(opening.line) + "; found " + describeToken(current()));
            consumeExplicitTerminator(TokenType::Switch, "switch", opening);
        }
        return statement;
    }

    validateBlockSyntax(BlockSyntax::Legacy, token);
    consume(
        TokenType::Colon,
        "expected '{' after switch expression (or ':' for legacy syntax)"
    );

    skipNewlines();

    while (
        !isAtEnd() &&
        !check(TokenType::End)
    ) {

        if (check(TokenType::Case)) {

            auto caseNode =
                parseCase();

            if (caseNode) {

                auto* raw =
                    dynamic_cast<
                        zplus::ast::CaseStatement*
                    >(
                        caseNode.release()
                    );

                if (raw) {
                    statement->cases.emplace_back(
                        raw
                    );
                }
            }

        } else if (match(TokenType::Default)) {

            statement->hasDefault = true;

            consume(
                TokenType::Colon,
                "expected ':' after 'default'"
            );

            skipNewlines();

            statement->defaultBody =
                parseUntil(
                    TokenType::End
                );

        } else {

            error(
                "expected 'case', 'default', or 'end' in switch"
            );

            synchronizeWithProgress();
        }

        skipNewlines();
    }

    consume(
        TokenType::End,
        "expected 'end' after switch"
    );

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseCase() {

    const Token token =
        consume(
            TokenType::Case,
            "expected 'case'"
        );

    auto statement =
        std::make_unique<
            zplus::ast::CaseStatement
        >();

    setLocation(
        *statement,
        token
    );

    statement->value =
        parseExpression();

    if (!statement->value) {
        return nullptr;
    }

    consume(
        TokenType::Colon,
        "expected ':' after case value"
    );

    skipNewlines();

    while (
        !isAtEnd() &&
        !check(TokenType::Case) &&
        !check(TokenType::Default) &&
        !check(TokenType::End)
    ) {

        auto child =
            parseStatement();

        if (child) {

            statement->body.push_back(
                std::move(child)
            );

        } else {

            synchronizeWithProgress();
        }

        skipNewlines();
    }

    return statement;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseStruct() {

    const Token token =
        consume(
            TokenType::Struct,
            "expected 'struct'"
        );

    auto declaration =
        std::make_unique<
            zplus::ast::StructDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    if (!check(TokenType::Identifier)) {

        error(
            "expected struct name"
        );

        return nullptr;
    }

    declaration->name = current().value;
    declaration->nameLocation = zplus::ast::Location(
        current().line, current().column, current().sourceFile);

    advance();
    if (match(TokenType::As)) {
        if (!check(TokenType::String)) {
            error("external struct name must be a string literal after 'as'");
        } else {
            declaration->externalName = advance().value;
        }
    }

    declaration->genericParameters = parseGenericParameters();
    const auto parseAlignment = [this](std::size_t& output,
                                       const std::string& owner) {
        if (!check(TokenType::Identifier) || current().value != "align") {
            return false;
        }
        advance();
        consume(TokenType::LeftParen, "expected '(' after 'align'");
        if (!check(TokenType::Number)) {
            error("alignment must be a positive power-of-two integer");
            return true;
        }
        const Token value = current();
        advance();
        consume(TokenType::RightParen, "expected ')' after alignment");
        try {
            const unsigned long long parsed = std::stoull(value.value);
            if (parsed == 0 || (parsed & (parsed - 1)) != 0 ||
                parsed > std::numeric_limits<std::size_t>::max()) {
                errorAt(value, owner + " alignment must be a representable "
                    "positive power of two");
            } else {
                output = static_cast<std::size_t>(parsed);
            }
        } catch (...) {
            errorAt(value, owner + " alignment is outside the supported range");
        }
        return true;
    };
    while (check(TokenType::Identifier) &&
           (current().value == "packed" || current().value == "align" ||
            current().value == "native")) {
        if (match(TokenType::Identifier)) {
            const std::string modifier = previous().value;
            if (modifier == "packed") {
                if (declaration->packed) {
                    errorAt(previous(), "duplicate 'packed' struct modifier");
                }
                declaration->packed = true;
                declaration->nativeLayout = true;
            } else if (modifier == "native") {
                declaration->nativeLayout = true;
            } else {
                // Put the consumed name back into the parser's alignment path
                // by parsing the same spelling directly here.
                consume(TokenType::LeftParen, "expected '(' after 'align'");
                if (!check(TokenType::Number)) {
                    error("alignment must be a positive power-of-two integer");
                } else {
                    const Token value = current();
                    advance();
                    consume(TokenType::RightParen, "expected ')' after alignment");
                    try {
                        const unsigned long long parsed = std::stoull(value.value);
                        if (parsed == 0 || (parsed & (parsed - 1)) != 0 ||
                            parsed > std::numeric_limits<std::size_t>::max()) {
                            errorAt(value, "struct alignment must be a representable "
                                "positive power of two");
                        } else {
                            declaration->explicitAlignment =
                                static_cast<std::size_t>(parsed);
                            declaration->nativeLayout = true;
                        }
                    } catch (...) {
                        errorAt(value, "struct alignment is outside the supported range");
                    }
                }
            }
        }
    }
    const bool braced = match(TokenType::LeftBrace);
    const Token opening = braced ? previous() : token;
    if (braced) {
        validateBlockSyntax(BlockSyntax::Braced, opening);
        blockSyntaxStack_.push_back(BlockSyntax::Braced);
    } else {
        validateBlockSyntax(BlockSyntax::Legacy, token);
        consume(TokenType::Colon, "expected '{' after struct name");
    }

    skipNewlines();

    while (
        !isAtEnd() &&
        !(braced ? check(TokenType::RightBrace) : check(TokenType::End))
    ) {

        if (!check(TokenType::Identifier)) {

            error(
                "expected struct field name"
            );

            synchronizeWithProgress();
            continue;
        }

        const Token fieldToken =
            current();

        auto field =
            std::make_unique<
                zplus::ast::StructField
            >();

        setLocation(
            *field,
            fieldToken
        );

        field->name =
            current().value;

        advance();

        if (match(TokenType::Colon)) {

            field->type =
                parseType();

            if (!field->type) {
                synchronizeWithProgress();
                continue;
            }
        }

        parseAlignment(field->explicitAlignment,
                       "field '" + field->name + "'");
        if (field->explicitAlignment != 0) {
            declaration->nativeLayout = true;
        }

        if (match(TokenType::Equal)) {

            field->defaultValue =
                parseExpression();
        }

        declaration->fields.push_back(
            std::move(field)
        );

        consumeOptionalSemicolon();

        if (check(TokenType::Newline)) {
            advance();
        }

        skipNewlines();
    }

    if (braced) {
        if (match(TokenType::RightBrace)) {
            blockSyntaxStack_.pop_back();
            consumeExplicitTerminator(TokenType::Struct, "struct", opening);
        } else {
            blockSyntaxStack_.pop_back();
            errorAt(current(), "expected '}' to close 'struct' block opened at line " +
                std::to_string(opening.line) + "; found " + describeToken(current()));
            consumeExplicitTerminator(TokenType::Struct, "struct", opening);
        }
    } else {
        consume(TokenType::End, "expected 'end' after struct");
    }

    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseClass() {

    const Token token =
        consume(
            TokenType::Class,
            "expected 'class'"
        );

    auto declaration =
        std::make_unique<
            zplus::ast::ClassDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    if (!check(TokenType::Identifier)) {

        error(
            "expected class name"
        );

        return nullptr;
    }

    declaration->name = current().value;
    declaration->nameLocation = zplus::ast::Location(
        current().line, current().column, current().sourceFile);

    advance();

    declaration->genericParameters = parseGenericParameters();
    const bool braced = match(TokenType::LeftBrace);
    const Token opening = braced ? previous() : token;
    if (braced) {
        validateBlockSyntax(BlockSyntax::Braced, opening);
        blockSyntaxStack_.push_back(BlockSyntax::Braced);
    } else {
        validateBlockSyntax(BlockSyntax::Legacy, token);
        consume(TokenType::Colon, "expected '{' after class name");
    }

    skipNewlines();

    while (
        !isAtEnd() &&
        !(braced ? check(TokenType::RightBrace) : check(TokenType::End))
    ) {

        using Visibility = zplus::ast::MemberVisibility;
        Visibility visibility = Visibility::Public;
        bool sawVisibility = false;
        const auto isVisibilityToken = [this]() {
            return check(TokenType::Pub) || check(TokenType::Public) ||
                   check(TokenType::Private) || check(TokenType::Protected);
        };
        while (isVisibilityToken()) {
            const Token modifier = current();
            Visibility parsed = Visibility::Public;
            if (match(TokenType::Private)) {
                parsed = Visibility::Private;
            } else if (match(TokenType::Protected)) {
                parsed = Visibility::Protected;
            } else {
                advance(); // `pub` and `public` are equivalent.
            }
            if (sawVisibility) {
                errorAt(modifier, "duplicate or conflicting class-member visibility modifier");
            }
            visibility = parsed;
            sawVisibility = true;
        }


        if (check(TokenType::Fn)) {

            auto method =
                parseFunction();

            if (method) {

                auto* function =
                    dynamic_cast<
                        zplus::ast::FunctionDeclaration*
                    >(
                        method.release()
                    );

                if (function) {
                    function->ownerClass = declaration->name;
                    function->internalName =
                        declaration->name + "::" + function->name;
                    function->memberVisibility = visibility;

                    declaration->methods.emplace_back(
                        function
                    );
                }
            }

            skipNewlines();
            continue;
        }


        const bool hasLet = match(TokenType::Let);
        if (check(TokenType::Identifier)) {

            const Token fieldToken =
                current();

            auto field =
                std::make_unique<
                    zplus::ast::ClassField
                >();

            setLocation(
                *field,
                fieldToken
            );

            field->name =
                current().value;
            field->visibility = visibility;

            advance();

            if (match(TokenType::Colon)) {

                field->type =
                    parseType();

                if (!field->type) {
                    synchronizeWithProgress();
                    continue;
                }
            }

            if (match(TokenType::Equal)) {

                field->initializer =
                    parseExpression();
            }

            declaration->fields.push_back(
                std::move(field)
            );

            consumeOptionalSemicolon();

            if (check(TokenType::Newline)) {
                advance();
            }

            skipNewlines();
            continue;
        }

        if (hasLet) {
            error("expected class field name after 'let'");
        }

        error(
            "expected class field or method"
        );

        synchronizeWithProgress();
        skipNewlines();
    }

    if (braced) {
        if (match(TokenType::RightBrace)) {
            blockSyntaxStack_.pop_back();
            consumeExplicitTerminator(TokenType::Class, "class", opening);
        } else {
            blockSyntaxStack_.pop_back();
            errorAt(current(), "expected '}' to close 'class' block opened at line " +
                std::to_string(opening.line) + "; found " + describeToken(current()));
            consumeExplicitTerminator(TokenType::Class, "class", opening);
        }
    } else {
        consume(TokenType::End, "expected 'end' after class");
    }

    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseEnum() {

    const Token token =
        consume(
            TokenType::Enum,
            "expected 'enum'"
        );

    auto declaration =
        std::make_unique<
            zplus::ast::EnumDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    if (!check(TokenType::Identifier)) {

        error(
            "expected enum name"
        );

        return nullptr;
    }

    declaration->name = current().value;
    declaration->nameLocation = zplus::ast::Location(
        current().line, current().column, current().sourceFile);

    advance();

    const bool braced = match(TokenType::LeftBrace);
    const Token opening = braced ? previous() : token;
    if (braced) {
        validateBlockSyntax(BlockSyntax::Braced, opening);
        blockSyntaxStack_.push_back(BlockSyntax::Braced);
    } else {
        validateBlockSyntax(BlockSyntax::Legacy, token);
        consume(TokenType::Colon, "expected '{' after enum name");
    }

    skipNewlines();

    while (
        !isAtEnd() &&
        !(braced ? check(TokenType::RightBrace) : check(TokenType::End))
    ) {

        if (!check(TokenType::Identifier)) {

            error(
                "expected enum member"
            );

            synchronizeWithProgress();
            continue;
        }

        const Token memberToken =
            current();

        auto member =
            std::make_unique<
                zplus::ast::EnumValue
            >();

        setLocation(
            *member,
            memberToken
        );

        member->name =
            current().value;

        advance();

        if (match(TokenType::Equal)) {

            member->value =
                parseExpression();

            if (!member->value) {
                return nullptr;
            }
        }

        declaration->values.push_back(
            std::move(member)
        );

        if (match(TokenType::Comma)) {
            skipNewlines();
            continue;
        }

        if (check(TokenType::Semicolon)) {
            advance();
        }

        if (check(TokenType::Newline)) {
            advance();
        }

        skipNewlines();
    }

    if (braced) {
        if (match(TokenType::RightBrace)) {
            blockSyntaxStack_.pop_back();
            consumeExplicitTerminator(TokenType::Enum, "enum", opening);
        } else {
            blockSyntaxStack_.pop_back();
            errorAt(current(), "expected '}' to close 'enum' block opened at line " +
                std::to_string(opening.line) + "; found " + describeToken(current()));
            consumeExplicitTerminator(TokenType::Enum, "enum", opening);
        }
    } else {
        consume(TokenType::End, "expected 'end' after enum");
    }

    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseNamespace() {

    const Token token =
        consume(
            TokenType::Namespace,
            "expected 'namespace'"
        );

    auto declaration =
        std::make_unique<
            zplus::ast::NamespaceDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    if (!check(TokenType::Identifier)) {

        error(
            "expected namespace name"
        );

        return nullptr;
    }

    declaration->name =
        current().value;

    advance();

    if (match(TokenType::LeftBrace)) {
        const Token opening = previous();
        declaration->body = parseBracedBody(opening, "namespace");
        consumeExplicitTerminator(TokenType::Namespace, "namespace", opening);
    } else {
        validateBlockSyntax(BlockSyntax::Legacy, token);
        consume(TokenType::Colon, "expected '{' after namespace name");
        skipNewlines();
        declaration->body = parseUntil(TokenType::End);
        consume(TokenType::End, "expected 'end' after namespace");
    }

    std::function<void(std::vector<zplus::ast::Stmt>&, const std::string&)>
        assignNamespaceNames;
    assignNamespaceNames = [&](std::vector<zplus::ast::Stmt>& statements,
                               const std::string& namespaceName) {
        for (auto& child : statements) {
            if (!child) continue;
            zplus::ast::Statement* nested = child.get();
            if (auto* exported =
                    dynamic_cast<zplus::ast::ExportDeclaration*>(nested)) {
                nested = exported->declaration.get();
            }
            if (auto* function =
                    dynamic_cast<zplus::ast::FunctionDeclaration*>(nested)) {
                function->namespaceName = namespaceName;
                function->internalName =
                    namespaceName + "::" + function->name;
            } else if (auto* nestedNamespace =
                           dynamic_cast<zplus::ast::NamespaceDeclaration*>(nested)) {
                assignNamespaceNames(
                    nestedNamespace->body,
                    namespaceName + "::" + nestedNamespace->name
                );
            }
        }
    };
    assignNamespaceNames(declaration->body, declaration->name);

    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseImport() {

    const Token token =
        consume(
            TokenType::Import,
            "expected 'import'"
        );

    auto declaration =
        std::make_unique<
            zplus::ast::ImportDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    if (
        check(TokenType::String) ||
        check(TokenType::Identifier)
    ) {

        declaration->module =
            current().value;

        advance();

    } else {

        error(
            "expected module name after 'import'"
        );

        return nullptr;
    }

    if (match(TokenType::As)) {

        if (!check(TokenType::Identifier)) {

            error(
                "expected alias after 'as'"
            );

            return nullptr;
        }

        declaration->alias =
            current().value;

        advance();
    }

    consumeOptionalSemicolon();

    if (check(TokenType::Newline)) {
        advance();
    }

    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseUse() {
    const Token token =
        consume(TokenType::Use, "expected 'use'");

    auto declaration =
        std::make_unique<zplus::ast::UseDeclaration>();
    setLocation(*declaration, token);

    if (match(TokenType::String)) {
        declaration->path = previous().value;
    } else {
        const auto isModulePathToken = [](TokenType type) {
            switch (type) {
                case TokenType::Identifier:
                case TokenType::Number:
                case TokenType::Dot:
                case TokenType::Range:
                case TokenType::Slash:
                case TokenType::Backslash:
                case TokenType::Minus:
                case TokenType::NumberType:
                case TokenType::StringType:
                case TokenType::CharacterType:
                case TokenType::BooleanType:
                case TokenType::VoidType:
                    return true;
                default:
                    return false;
            }
        };
        while (isModulePathToken(current().type)) {
            declaration->path += current().value;
            advance();
        }
    }

    if (declaration->path.empty()) {
        error("expected a module path after 'use'");
        return nullptr;
    }

    if (match(TokenType::As)) {
        if (!check(TokenType::Identifier)) {
            error("expected module alias after 'as'");
            return nullptr;
        }
        declaration->alias = current().value;
        advance();
    }

    consumeOptionalSemicolon();
    return declaration;
}

std::unique_ptr<zplus::ast::Statement>
Parser::parsePublicDeclaration() {
    const Token token = consume(TokenType::Pub, "expected 'pub'");
    auto declaration = parseStatement();
    if (!declaration) return nullptr;

    if (auto* function =
            dynamic_cast<zplus::ast::FunctionDeclaration*>(declaration.get())) {
        function->isPublic = true;
    } else if (auto* variable =
                   dynamic_cast<zplus::ast::VariableDeclaration*>(declaration.get())) {
        variable->isPublic = true;
    } else if (auto* structure =
                   dynamic_cast<zplus::ast::StructDeclaration*>(declaration.get())) {
        structure->isPublic = true;
    } else if (auto* klass =
                   dynamic_cast<zplus::ast::ClassDeclaration*>(declaration.get())) {
        klass->isPublic = true;
    } else if (auto* enumeration =
                   dynamic_cast<zplus::ast::EnumDeclaration*>(declaration.get())) {
        enumeration->isPublic = true;
    } else {
        errorAt(token, "'pub' must precede a declaration");
        return nullptr;
    }
    return declaration;
}


std::unique_ptr<zplus::ast::Statement>
Parser::parseExport() {

    const Token token =
        consume(
            TokenType::Export,
            "expected 'export'"
        );

    auto declaration =
        std::make_unique<
            zplus::ast::ExportDeclaration
        >();

    setLocation(
        *declaration,
        token
    );

    declaration->declaration =
        parseStatement();

    if (!declaration->declaration) {
        return nullptr;
    }

    return declaration;
}


bool Parser::isStatementStart() const {

    switch (current().type) {

        case TokenType::Start:

        case TokenType::Let:
        case TokenType::Const:

        case TokenType::If:
        case TokenType::While:
        case TokenType::For:
        case TokenType::Repeat:

        case TokenType::Fn:

        case TokenType::Return:
        case TokenType::Try:
        case TokenType::Throw:
        case TokenType::Defer:
        case TokenType::Break:
        case TokenType::Continue:

        case TokenType::Switch:

        case TokenType::Struct:
        case TokenType::Class:
        case TokenType::Enum:

        case TokenType::Namespace:
        case TokenType::Import:
        case TokenType::Use:

        case TokenType::Pub:

        case TokenType::Export:

        case TokenType::Identifier:
        case TokenType::Number:
        case TokenType::String:
        case TokenType::Character:

        case TokenType::True:
        case TokenType::False:
        case TokenType::Null:

        case TokenType::LeftParen:
        case TokenType::LeftBracket:

        case TokenType::Plus:
        case TokenType::Minus:
        case TokenType::Exclamation:
        case TokenType::Not:
        case TokenType::BitNot:
        case TokenType::BitAnd:
        case TokenType::Star:
        case TokenType::PlusPlus:
        case TokenType::MinusMinus:

            return true;

        default:
            return false;
    }
}

bool Parser::isBinaryOperator(
    TokenType type
) const {

    switch (type) {

        case TokenType::Plus:
        case TokenType::Minus:
        case TokenType::Star:
        case TokenType::Slash:
        case TokenType::Percent:

        case TokenType::EqualEqual:
        case TokenType::NotEqual:

        case TokenType::Less:
        case TokenType::LessEqual:
        case TokenType::Greater:
        case TokenType::GreaterEqual:

        case TokenType::And:
        case TokenType::AndAnd:

        case TokenType::Or:
        case TokenType::OrOr:

        case TokenType::BitAnd:
        case TokenType::BitOr:
        case TokenType::BitXor:

        case TokenType::LeftShift:
        case TokenType::RightShift:

        case TokenType::Is:

            return true;

        default:
            return false;
    }
}


void Parser::synchronizeWithProgress() {
    const std::size_t before = current_;
    synchronize();
    if (current_ == before && !isAtEnd()) {
        advance();
    }
}

void Parser::synchronize() {

    if (isAtEnd()) {
        return;
    }

    while (!isAtEnd()) {

        if (check(TokenType::Newline)) {

            advance();
            return;
        }

        if (
            check(TokenType::End) ||
            check(TokenType::Else) ||
            check(TokenType::Stop)
        ) {
            return;
        }

        if (
            current_ > 0 &&
            isStatementStart()
        ) {
            return;
        }

        advance();
    }
}

} // namespace zplus::parser
