#pragma once

#include "AST.hpp"
#include "../Diagnostic.hpp"
#include "../lexer/Token.hpp"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace zplus::parser {

class Parser {

public:


    explicit Parser(
        std::vector<zplus::Token> tokens
    );


    std::unique_ptr<zplus::ast::Program>
    parse();


    const std::vector<zplus::Diagnostic>&
    errors() const {
        return errors_;
    }

    const std::vector<zplus::Diagnostic>&
    warnings() const {
        return warnings_;
    }

private:

    enum class BlockSyntax {
        Legacy,
        Braced
    };


    bool isAtEnd() const;

    const zplus::Token&
    current() const;

    const zplus::Token&
    previous() const;

    const zplus::Token&
    peek(
        std::size_t offset = 1
    ) const;

    bool check(
        zplus::TokenType type
    ) const;

    bool checkNext(
        zplus::TokenType type
    ) const;

    bool match(
        zplus::TokenType type
    );

    bool matchAny(
        std::initializer_list<
            zplus::TokenType
        > types
    );

    const zplus::Token&
    advance();


    const zplus::Token&
    consume(
        zplus::TokenType type,
        const std::string& message
    );


    void error(
        const std::string& message
    );

    void errorAt(
        const zplus::Token& token,
        const std::string& message
    );

    void warning(
        const zplus::Token& token,
        const std::string& message
    );


    void skipNewlines();

    void consumeNewline();

    bool matchNewline();

    void consumeOptionalSemicolon();


    std::unique_ptr<zplus::ast::Program>
    parseProgram();


    std::unique_ptr<zplus::ast::Statement>
    parseStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseDeclaration();

    std::unique_ptr<zplus::ast::Statement>
    parseVariable(
        bool constant
    );

    std::unique_ptr<zplus::ast::Statement>
    parseExpressionStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseReturnStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseThrowStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseTryStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseDeferStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseBreakStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseContinueStatement();


    std::unique_ptr<zplus::ast::Statement>
    parseStartBlock();

    std::vector<
        std::unique_ptr<zplus::ast::Statement>
    >
    parseBlock();

    std::vector<
        std::unique_ptr<zplus::ast::Statement>
    >
    parseUntil(
        zplus::TokenType endToken
    );

    std::vector<
        std::unique_ptr<zplus::ast::Statement>
    >
    parseBracedBody(
        const zplus::Token& opening,
        const std::string& blockName,
        bool stopAtElse = false,
        bool stopAtCatch = false
    );

    void consumeExplicitTerminator(
        zplus::TokenType expected,
        const std::string& blockName,
        const zplus::Token& opening
    );

    void validateBlockSyntax(
        BlockSyntax syntax,
        const zplus::Token& opening
    );


    std::unique_ptr<zplus::ast::Statement>
    parseIfStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseWhileStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseForStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseRepeatStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseSwitchStatement();

    std::unique_ptr<zplus::ast::Statement>
    parseCase();


    std::unique_ptr<zplus::ast::Statement>
    parseFunction();

    std::unique_ptr<zplus::ast::LambdaExpression>
    parseLambda();

    std::vector<
        std::unique_ptr<zplus::ast::Parameter>
    >
    parseParameters();


    std::unique_ptr<zplus::ast::Statement>
    parseStruct();

    std::unique_ptr<zplus::ast::Statement>
    parseClass();

    std::unique_ptr<zplus::ast::Statement>
    parseEnum();


    std::unique_ptr<zplus::ast::Statement>
    parseNamespace();

    std::unique_ptr<zplus::ast::Statement>
    parseImport();

    std::unique_ptr<zplus::ast::Statement>
    parseUse();

    std::unique_ptr<zplus::ast::Statement>
    parsePublicDeclaration();

    std::unique_ptr<zplus::ast::Statement>
    parseExport();


    std::unique_ptr<zplus::ast::Expression>
    parseCondition();


    std::unique_ptr<zplus::ast::Expression>
    parseExpression();

    std::unique_ptr<zplus::ast::Expression>
    parseAssignment();

    std::unique_ptr<zplus::ast::Expression>
    parseConditional();

    std::unique_ptr<zplus::ast::Expression>
    parseLogicalOr();

    std::unique_ptr<zplus::ast::Expression>
    parseLogicalAnd();

    std::unique_ptr<zplus::ast::Expression>
    parseBitwiseOr();

    std::unique_ptr<zplus::ast::Expression>
    parseBitwiseXor();

    std::unique_ptr<zplus::ast::Expression>
    parseBitwiseAnd();

    std::unique_ptr<zplus::ast::Expression>
    parseEquality();

    std::unique_ptr<zplus::ast::Expression>
    parseComparison();

    std::unique_ptr<zplus::ast::Expression>
    parseShift();

    std::unique_ptr<zplus::ast::Expression>
    parseTerm();

    std::unique_ptr<zplus::ast::Expression>
    parseFactor();

    std::unique_ptr<zplus::ast::Expression>
    parseUnary();

    std::unique_ptr<zplus::ast::Expression>
    parsePostfix();

    std::unique_ptr<zplus::ast::Expression>
    parsePrimary();


    std::unique_ptr<zplus::ast::Expression>
    parseCall(
        std::unique_ptr<zplus::ast::Expression> callee
    );

    std::unique_ptr<zplus::ast::Expression>
    parseIndex(
        std::unique_ptr<zplus::ast::Expression> object
    );

    std::unique_ptr<zplus::ast::Expression>
    parseMember(
        std::unique_ptr<zplus::ast::Expression> object
    );


    std::vector<
        std::unique_ptr<zplus::ast::Expression>
    >
    parseArguments();


    std::unique_ptr<zplus::ast::Type>
    parseType();

    std::vector<zplus::ast::GenericParameter>
    parseGenericParameters();

    std::vector<std::unique_ptr<zplus::ast::Type>>
    parseTypeArguments();

    const zplus::Token& consumeGenericGreater(const std::string& message);

    bool looksLikeGenericCall() const;

    bool isTypeStart() const;

    bool isTypeToken(
        zplus::TokenType type
    ) const;


    bool isStatementStart() const;

    bool isBinaryOperator(
        zplus::TokenType type
    ) const;

    bool isUnaryOperator(
        zplus::TokenType type
    ) const;

    bool isAssignmentOperator(
        zplus::TokenType type
    ) const;

    void synchronize();
    void synchronizeWithProgress();

private:


    std::vector<zplus::Token> tokens_;

    std::size_t current_ = 0;
    std::size_t syntheticNameCounter_ = 0;
    std::vector<BlockSyntax> blockSyntaxStack_;
    bool parsingExternDeclaration_ = false;


    std::vector<zplus::Diagnostic> errors_;
    std::vector<zplus::Diagnostic> warnings_;
};

} // namespace zplus::parser
