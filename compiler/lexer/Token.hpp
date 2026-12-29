#pragma once

#include <string>

namespace zplus {


enum class TokenType {


    EndOfFile,
    Unknown,
    Newline,


    Identifier,
    Number,
    String,
    Character,


    True,
    False,
    Null,


    Start,
    Stop,


    Let,
    Const,


    NumberType,
    StringType,
    CharacterType,
    BooleanType,
    VoidType,


    Fn,
    Extern,
    Return,
    Try,
    Catch,
    Throw,
    Defer,


    If,
    Else,

    Repeat,
    While,
    For,

    End,

    Break,
    Continue,


    Switch,
    Case,
    Default,


    Struct,
    Class,
    Enum,

    Public,
    Pub,
    Private,
    Protected,

    This,


    Namespace,
    Import,
    Use,
    Export,


    Say,
    Printz,


    And,
    Or,
    Not,


    LeftParen,
    RightParen,


    LeftBracket,
    RightBracket,


    LeftBrace,
    RightBrace,


    Comma,
    Colon,
    Dot,
    Range,
    Semicolon,


    Plus,
    Minus,
    Star,
    Slash,
    Percent,

    PlusPlus,
    MinusMinus,


    Equal,

    PlusEqual,
    MinusEqual,
    StarEqual,
    SlashEqual,
    PercentEqual,

    AndEqual,
    OrEqual,
    XorEqual,

    LeftShiftEqual,
    RightShiftEqual,


    EqualEqual,
    NotEqual,

    Less,
    Greater,

    LessEqual,
    GreaterEqual,


    AndAnd,
    OrOr,
    Exclamation,


    BitAnd,
    BitOr,
    BitXor,
    BitNot,

    LeftShift,
    RightShift,


    Arrow,
    DoubleColon,


    Question,


    As,
    Is,
    Unsafe,


    Hash,
    At,
    Backslash
};


struct Token {

    TokenType type = TokenType::Unknown;

    std::string value;

    int line = 1;
    int column = 1;
    std::string sourceFile;


    Token() = default;


    Token(
        TokenType tokenType,
        std::string tokenValue,
        int tokenLine = 1,
        int tokenColumn = 1,
        std::string tokenSourceFile = {}
    )
        : type(tokenType),
          value(std::move(tokenValue)),
          line(tokenLine),
          column(tokenColumn),
          sourceFile(std::move(tokenSourceFile)) {
    }
};


const char* tokenTypeName(TokenType type);


inline bool isEnd(const Token& token) {
    return token.type == TokenType::EndOfFile;
}

inline bool isNewline(const Token& token) {
    return token.type == TokenType::Newline;
}

inline bool isIdentifier(const Token& token) {
    return token.type == TokenType::Identifier;
}

} // namespace zplus