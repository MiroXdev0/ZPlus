#pragma once

#include "../Diagnostic.hpp"
#include "../parser/AST.hpp"
#include "BuiltinRegistry.hpp"
#include "Type.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace zplus::semantic {


struct Symbol {

    std::string name;

    Type type;

    bool isConst = false;

    bool isFunction = false;

    bool initialized = false;

    bool isBuiltin = false;

    bool isPublic = false;

    std::string originalName;
    std::string moduleName;
    std::string sourceFile;
    std::string bindingName;
};


class Analyzer {

public:


    Analyzer();


    bool analyze(
        const zplus::ast::Program& program
    );


    const std::vector<zplus::Diagnostic>& errors() const {
        return errors_;
    }

    const std::vector<zplus::Diagnostic>& warnings() const {
        return warnings_;
    }

    bool hasErrors() const {
        return !errors_.empty();
    }

    const BuiltinRegistry& builtinRegistry() const noexcept {
        return builtinRegistry_;
    }


private:


    void enterScope();

    void exitScope();

    Symbol* findSymbol(
        const std::string& name
    );

    const Symbol* findSymbol(
        const std::string& name
    ) const;

    const Symbol* findModuleSymbol(
        const std::string& module,
        const std::string& name
    ) const;

    std::string moduleNameForFile(const std::string& sourceFile) const;

    std::string createBindingName();

    bool declareSymbol(
        const Symbol& symbol
    );


    void error(
        const zplus::ast::Node& node,
        const std::string& message,
        zplus::DiagnosticCategory category = zplus::DiagnosticCategory::Semantic
    );

    void error(
        const zplus::ast::Location& location,
        const std::string& message,
        zplus::DiagnosticCategory category = zplus::DiagnosticCategory::Semantic
    );

    void warning(
        const zplus::ast::Node& node,
        const std::string& message
    );


    bool isUnknown(
        const Type& type
    ) const;

    bool isNumeric(
        const Type& type
    ) const;

    bool isBoolean(
        const Type& type
    ) const;

    std::string typeName(
        const Type& type
    ) const;

    bool typesEqual(
        const Type& left,
        const Type& right
    ) const;

    bool isAssignable(
        const Type& target,
        const Type& value
    ) const;


    Type resolveType(
        const zplus::ast::Type& type
    );

    void pushGenericTypeParameters(
        const std::vector<zplus::ast::GenericParameter>& parameters,
        const std::string& owner
    );

    void popGenericTypeParameters();

    std::vector<GenericTypeParameter> activeGenericTypeParameters() const;

    const Type* findGenericTypeParameter(const std::string& name) const;


    void predeclareTypes(
        const std::vector<zplus::ast::Stmt>& statements
    );

    void predeclareFunctions(
        const std::vector<zplus::ast::Stmt>& statements
    );


    void analyzeStatement(
        const zplus::ast::Statement& statement
    );

    void analyzeStart(
        const zplus::ast::StartStatement& statement
    );

    void analyzeBlock(
        const std::vector<zplus::ast::Stmt>& statements
    );

    void analyzeVariable(
        const zplus::ast::VariableDeclaration& statement
    );

    void analyzeAssignmentStatement(
        const zplus::ast::AssignmentStatement& statement
    );

    void analyzeExpressionStatement(
        const zplus::ast::ExpressionStatement& statement
    );

    void analyzeReturn(
        const zplus::ast::ReturnStatement& statement
    );

    void analyzeThrow(
        const zplus::ast::ThrowStatement& statement
    );

    void analyzeTry(
        const zplus::ast::TryStatement& statement
    );

    void analyzeDefer(
        const zplus::ast::DeferStatement& statement
    );

    void analyzeIf(
        const zplus::ast::IfStatement& statement
    );

    void analyzeWhile(
        const zplus::ast::WhileStatement& statement
    );

    void analyzeFor(
        const zplus::ast::ForStatement& statement
    );

    void analyzeRepeat(
        const zplus::ast::RepeatStatement& statement
    );

    void analyzeBreak(
        const zplus::ast::BreakStatement& statement
    );

    void analyzeContinue(
        const zplus::ast::ContinueStatement& statement
    );

    void analyzeFunction(
        const zplus::ast::FunctionDeclaration& statement
    );

    void analyzeSwitch(
        const zplus::ast::SwitchStatement& statement
    );

    void analyzeStruct(
        const zplus::ast::StructDeclaration& statement
    );

    void analyzeClass(
        const zplus::ast::ClassDeclaration& statement
    );

    void analyzeEnum(
        const zplus::ast::EnumDeclaration& statement
    );

    void analyzeNamespace(
        const zplus::ast::NamespaceDeclaration& statement
    );

    void analyzeImport(
        const zplus::ast::ImportDeclaration& statement
    );

    void analyzeUse(
        const zplus::ast::UseDeclaration& statement
    );

    void analyzeExport(
        const zplus::ast::ExportDeclaration& statement
    );


    Type expressionType(
        const zplus::ast::Expression& expression
    );

    Type typeOfLiteral(
        const zplus::ast::Literal& expression
    );

    Type typeOfIdentifier(
        const zplus::ast::Identifier& expression
    );

    Type typeOfUnary(
        const zplus::ast::UnaryExpression& expression
    );

    Type typeOfBinary(
        const zplus::ast::BinaryExpression& expression
    );

    Type typeOfAssignment(
        const zplus::ast::AssignmentExpression& expression
    );

    Type typeOfConditional(
        const zplus::ast::ConditionalExpression& expression
    );

    Type typeOfLambda(
        const zplus::ast::LambdaExpression& expression
    );

    Type typeOfCall(
        const zplus::ast::CallExpression& expression
    );

    Type typeOfMember(
        const zplus::ast::MemberExpression& expression
    );

    Type typeOfIndex(
        const zplus::ast::IndexExpression& expression
    );

    Type typeOfArray(
        const zplus::ast::ArrayExpression& expression
    );

    std::optional<std::size_t> nativeSizeOf(const Type& type);


    bool isValidAssignmentTarget(
        const zplus::ast::Expression& target
    ) const;

    Type targetType(
        const zplus::ast::Expression& target
    );

    void markDefinitelyAssigned(
        const zplus::ast::Identifier& identifier
    );

    bool isDefinitelyAssigned(
        const Symbol& symbol
    ) const;

    void markDefinitelyAssigned(
        const Symbol& symbol
    );

    using DefiniteAssignmentState =
        std::unordered_map<std::string, bool>;

    DefiniteAssignmentState snapshotDefiniteAssignment() const;

    void restoreDefiniteAssignment(
        const DefiniteAssignmentState& state
    );

    void mergeDefiniteAssignment(
        const DefiniteAssignmentState& left,
        const DefiniteAssignmentState& right
    );

    enum class ControlFlowOutcome {
        Normal,
        Returns,
        Throws,
        Breaks,
        Continues
    };

    ControlFlowOutcome analyzeControlFlow(
        const zplus::ast::Statement& statement
    );

    ControlFlowOutcome analyzeControlFlowBlock(
        const std::vector<zplus::ast::Stmt>& statements
    );


    bool insideLoop() const {
        return loopDepth_ > 0;
    }

    bool insideFunction() const {
        return functionDepth_ > 0;
    }


private:


    using Scope =
        std::unordered_map<
            std::string,
            Symbol
        >;

    std::vector<Scope> scopes_;
    std::vector<std::unordered_map<std::string, Type>> genericTypeScopes_;
    std::vector<std::vector<GenericTypeParameter>> genericParameterScopes_;


    std::unordered_map<
        std::string,
        Type
    > userTypes_;

    std::unordered_map<
        std::string,
        const zplus::ast::StructDeclaration*
    > structDeclarations_;
    std::unordered_map<std::string, const zplus::ast::ClassDeclaration*>
        classDeclarations_;
    std::unordered_map<std::string, const zplus::ast::EnumDeclaration*>
        enumDeclarations_;
    std::unordered_map<std::uint16_t, zplus::ast::Location> interruptVectors_;

    std::string currentClassName_;

    std::unordered_map<std::string, std::string> moduleNamesByFile_;

    std::unordered_map<std::string, std::string> privateTypeOwners_;
    std::unordered_set<std::string> ambiguousPublicTypeNames_;


    std::vector<zplus::Diagnostic> errors_;
    std::vector<zplus::Diagnostic> warnings_;
    BuiltinRegistry builtinRegistry_;


    std::size_t loopDepth_ = 0;

    std::size_t functionDepth_ = 0;

    DefiniteAssignmentState definiteAssignment_;


    Type currentReturnType_ =
        Type::voidType();

    std::string currentFunctionName_;
    bool currentInterruptFunction_ = false;

    std::size_t nextBindingId_ = 0;

    std::string currentModuleName_;
    std::size_t unsafeDepth_ = 0;
    std::optional<Type> expectedExpressionType_;
};

} // namespace zplus::semantic
