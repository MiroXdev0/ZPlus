#include "Token.hpp"

namespace zplus {


const char* tokenTypeName(TokenType type) {

    switch (type) {


        case TokenType::EndOfFile: return "EOF";
        case TokenType::Unknown:   return "Unknown";
        case TokenType::Newline:   return "Newline";


        case TokenType::Identifier: return "Identifier";
        case TokenType::Number:     return "Number";
        case TokenType::String:     return "String";
        case TokenType::Character:  return "Character";


        case TokenType::True:  return "True";
        case TokenType::False: return "False";
        case TokenType::Null:  return "Null";


        case TokenType::Start: return "Start";
        case TokenType::Stop:  return "Stop";


        case TokenType::Let:   return "Let";
        case TokenType::Const: return "Const";


        case TokenType::NumberType:
            return "NumberType";

        case TokenType::StringType:
            return "StringType";

        case TokenType::CharacterType:
            return "CharacterType";

        case TokenType::BooleanType:
            return "BooleanType";

        case TokenType::VoidType:
            return "VoidType";


        case TokenType::Fn:     return "Fn";
        case TokenType::Extern: return "Extern";
        case TokenType::Return: return "Return";
        case TokenType::Try:    return "Try";
        case TokenType::Catch:  return "Catch";
        case TokenType::Throw:  return "Throw";
        case TokenType::Defer:  return "Defer";


        case TokenType::If:       return "If";
        case TokenType::Else:     return "Else";
        case TokenType::Repeat:   return "Repeat";
        case TokenType::While:    return "While";
        case TokenType::For:      return "For";
        case TokenType::End:      return "End";
        case TokenType::Break:    return "Break";
        case TokenType::Continue: return "Continue";


        case TokenType::Switch:  return "Switch";
        case TokenType::Case:    return "Case";
        case TokenType::Default: return "Default";


        case TokenType::Struct:    return "Struct";
        case TokenType::Class:     return "Class";
        case TokenType::Enum:      return "Enum";
        case TokenType::Public:    return "Public";
        case TokenType::Pub:       return "Pub";
        case TokenType::Private:   return "Private";
        case TokenType::Protected: return "Protected";
        case TokenType::This:      return "This";


        case TokenType::Namespace: return "Namespace";
        case TokenType::Import:    return "Import";
        case TokenType::Use:       return "Use";
        case TokenType::Export:    return "Export";


        case TokenType::Say:    return "Say";
        case TokenType::Printz: return "Printz";


        case TokenType::And: return "And";
        case TokenType::Or:  return "Or";
        case TokenType::Not: return "Not";


        case TokenType::LeftParen:
            return "LeftParen";

        case TokenType::RightParen:
            return "RightParen";


        case TokenType::LeftBracket:
            return "LeftBracket";

        case TokenType::RightBracket:
            return "RightBracket";


        case TokenType::LeftBrace:
            return "LeftBrace";

        case TokenType::RightBrace:
            return "RightBrace";


        case TokenType::Comma:     return "Comma";
        case TokenType::Colon:     return "Colon";
        case TokenType::Dot:       return "Dot";
        case TokenType::Range:     return "Range";
        case TokenType::Semicolon: return "Semicolon";


        case TokenType::Plus:    return "Plus";
        case TokenType::Minus:   return "Minus";
        case TokenType::Star:    return "Star";
        case TokenType::Slash:   return "Slash";
        case TokenType::Percent: return "Percent";


        case TokenType::PlusPlus:
            return "PlusPlus";

        case TokenType::MinusMinus:
            return "MinusMinus";


        case TokenType::Equal:
            return "Equal";

        case TokenType::PlusEqual:
            return "PlusEqual";

        case TokenType::MinusEqual:
            return "MinusEqual";

        case TokenType::StarEqual:
            return "StarEqual";

        case TokenType::SlashEqual:
            return "SlashEqual";

        case TokenType::PercentEqual:
            return "PercentEqual";

        case TokenType::AndEqual:
            return "AndEqual";

        case TokenType::OrEqual:
            return "OrEqual";

        case TokenType::XorEqual:
            return "XorEqual";

        case TokenType::LeftShiftEqual:
            return "LeftShiftEqual";

        case TokenType::RightShiftEqual:
            return "RightShiftEqual";


        case TokenType::EqualEqual:
            return "EqualEqual";

        case TokenType::NotEqual:
            return "NotEqual";

        case TokenType::Less:
            return "Less";

        case TokenType::Greater:
            return "Greater";

        case TokenType::LessEqual:
            return "LessEqual";

        case TokenType::GreaterEqual:
            return "GreaterEqual";


        case TokenType::AndAnd:
            return "AndAnd";

        case TokenType::OrOr:
            return "OrOr";

        case TokenType::Exclamation:
            return "Exclamation";


        case TokenType::BitAnd:
            return "BitAnd";

        case TokenType::BitOr:
            return "BitOr";

        case TokenType::BitXor:
            return "BitXor";

        case TokenType::BitNot:
            return "BitNot";

        case TokenType::LeftShift:
            return "LeftShift";

        case TokenType::RightShift:
            return "RightShift";


        case TokenType::Arrow:
            return "Arrow";

        case TokenType::DoubleColon:
            return "DoubleColon";


        case TokenType::Question:
            return "Question";


        case TokenType::As:
            return "As";

        case TokenType::Is:
            return "Is";
        case TokenType::Unsafe:
            return "Unsafe";


        case TokenType::Hash:
            return "Hash";

        case TokenType::At:
            return "At";

        case TokenType::Backslash:
            return "Backslash";
    }

    return "Unknown";
}

} // namespace zplus