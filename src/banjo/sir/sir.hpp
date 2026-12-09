#ifndef BANJO_SIR_H
#define BANJO_SIR_H

#include "banjo/source/module_path.hpp"
#include "banjo/utils/arena.hpp"
#include "banjo/utils/dynamic_pointer.hpp"
#include "banjo/utils/large_int.hpp"
#include "banjo/utils/string_arena.hpp"
#include "banjo/utils/truth_table.hpp"
#include "banjo/utils/typed_arena.hpp"
#include "banjo/utils/utils.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace banjo {
struct ASTNode;
} // namespace banjo

namespace banjo::sir {

struct IntLiteral;
struct FPLiteral;
struct BoolLiteral;
struct CharLiteral;
struct NullLiteral;
struct NoneLiteral;
struct UndefinedLiteral;
struct ArrayLiteral;
struct StringLiteral;
struct StructLiteral;
struct UnionCaseLiteral;
struct MapLiteral;
struct ClosureLiteral;
struct SymbolExpr;
struct BinaryExpr;
struct UnaryExpr;
struct CastExpr;
struct IndexExpr;
struct CallExpr;
struct FieldExpr;
struct RangeExpr;
struct IfExpr;
struct ReturnExpr;
struct TryExpr;
struct TupleExpr;
struct CoercionExpr;
struct SpecializeExpr;
enum class Primitive;
struct PrimitiveType;
struct PointerType;
struct StaticArrayType;
struct FuncType;
struct OptionalType;
struct ResultType;
struct ArrayType;
struct MapType;
struct ClosureType;
struct ReferenceType;
struct NeverType;
struct IdentExpr;
struct StarExpr;
struct BracketExpr;
struct DotExpr;
enum class PseudoTypeKind;
struct PseudoType;
struct MetaAccess;
struct MetaFieldExpr;
struct MetaCallExpr;
struct InitExpr;
struct MoveExpr;
struct DeinitExpr;
struct TypeCheckExpr;
struct BuiltinExpr;
struct PlaceholderExpr;
struct VarStmt;
struct AssignStmt;
struct CompAssignStmt;
struct SwitchStmt;
struct TryStmt;
struct WhileStmt;
struct ForStmt;
struct LoopStmt;
struct ContinueStmt;
struct BreakStmt;
struct MetaIfStmt;
struct MetaForStmt;
struct ExpandedMetaStmt;
struct FuncDef;
struct FuncDecl;
struct NativeFuncDecl;
struct ConstDef;
struct StructDef;
struct StructField;
struct VarDecl;
struct NativeVarDecl;
struct EnumDef;
struct EnumVariant;
struct UnionDef;
struct UnionCase;
struct ProtoDef;
struct TypeAlias;
struct UseDecl;
struct UseIdent;
struct UseDotExpr;
struct UseRebind;
struct UseList;
struct Error;

struct Unit;
struct DeclBlock;
struct Block;
struct SymbolTable;
struct OverloadSet;
struct DefaultMethod;
struct GenericParam;
struct TypeNarrowing;
struct GuardedSymbol;
struct Ident;
struct Module;
struct Param;
struct Local;
struct ProtoFuncDecl;

class Expr;
class Stmt;
class Decl;
class Symbol;
class UseItem;

constexpr std::string_view ERROR_TOKEN_VALUE = "[error]";
constexpr std::string_view COMPLETION_TOKEN_VALUE = "[completion]";

typedef std::variant<Block *, DeclBlock *> MetaBlock;

enum class ExprCategory : std::uint8_t {
    VALUE,
    TYPE,
    VALUE_OR_TYPE,
    PROTO,
    OVERLOAD_SET,
    META_ACCESS,
    OTHER,
};

template <typename T>
struct Concrete {
    T *def;
    std::span<Expr> generic_args;

    bool is_specialization() const { return !generic_args.empty(); }

    bool operator==(const Concrete<T> &other) const {
        return def == other.def && utils::equal(generic_args, other.generic_args);
    }

    bool operator!=(const Concrete<T> &other) const { return !(*this == other); }
};

class Expr {
    friend class Comparison;

    std::variant<
        IntLiteral *,       // 0
        FPLiteral *,        // 1
        BoolLiteral *,      // 2
        CharLiteral *,      // 3
        NullLiteral *,      // 4
        NoneLiteral *,      // 5
        UndefinedLiteral *, // 6
        ArrayLiteral *,     // 7
        StringLiteral *,    // 8
        StructLiteral *,    // 9
        UnionCaseLiteral *, // 10
        MapLiteral *,       // 11
        ClosureLiteral *,   // 12
        SymbolExpr *,       // 13
        BinaryExpr *,       // 14
        UnaryExpr *,        // 15
        CastExpr *,         // 16
        IndexExpr *,        // 17
        CallExpr *,         // 18
        FieldExpr *,        // 19
        RangeExpr *,        // 20
        IfExpr *,           // 21
        ReturnExpr *,       // 22
        TryExpr *,          // 23
        TupleExpr *,        // 24
        CoercionExpr *,     // 25
        SpecializeExpr *,   // 26
        PrimitiveType *,    // 27
        PointerType *,      // 28
        StaticArrayType *,  // 29
        FuncType *,         // 30
        OptionalType *,     // 31
        ResultType *,       // 32
        ArrayType *,        // 33
        MapType *,          // 34
        ClosureType *,      // 35
        ReferenceType *,    // 36
        NeverType *,        // 37
        IdentExpr *,        // 38
        StarExpr *,         // 39
        BracketExpr *,      // 40
        DotExpr *,          // 41
        PseudoType *,       // 42
        MetaAccess *,       // 43
        MetaFieldExpr *,    // 44
        MetaCallExpr *,     // 45
        InitExpr *,         // 46
        MoveExpr *,         // 47
        DeinitExpr *,       // 48
        TypeCheckExpr *,    // 49
        BuiltinExpr *,      // 50
        PlaceholderExpr *,  // 51
        Error *,            // 52
        std::nullptr_t>     // 53
        kind;

public:
    Expr() : kind(nullptr) {}

    template <typename T>
    Expr(T value) : kind(std::move(value)) {}

    template <typename T>
    bool is() const {
        return std::holds_alternative<T *>(kind);
    }

    template <typename T>
    bool is_symbol() const;

    template <typename T>
    T &as() {
        return *std::get<T *>(kind);
    }

    template <typename T>
    const T &as() const {
        return *std::get<T *>(kind);
    }

    template <typename T>
    T &as_symbol();

    template <typename T>
    const T &as_symbol() const;

    template <typename T>
    Concrete<T> as_concrete() const;

    template <typename T>
    T *match() {
        auto result = std::get_if<T *>(&kind);
        return result ? *result : nullptr;
    }

    template <typename T>
    const T *match() const {
        auto result = std::get_if<T *>(&kind);
        return result ? *result : nullptr;
    }

    template <typename T>
    T *match_symbol();

    template <typename T>
    const T *match_symbol() const;

    template <typename T>
    std::optional<Concrete<T>> match_concrete() const;

    template <typename T>
    std::optional<Concrete<T>> match_specialization();

    template <typename T>
    std::optional<Concrete<T>> match_specialization(T &symbol);

    operator bool() const { return !std::holds_alternative<std::nullptr_t>(kind); }
    bool operator==(const Expr &other) const;
    bool operator!=(const Expr &other) const { return !(*this == other); }

    Expr get_type() const;

    ExprCategory get_category() const;
    bool is_type() const;
    bool is_primitive_type(Primitive primitive) const;
    bool is_int_type() const;
    bool is_signed_type() const;
    bool is_unsigned_type() const;
    bool is_fp_type() const;
    bool is_number_type() const;
    bool is_addr_like_type() const;
    std::optional<Concrete<ProtoDef>> match_proto_ptr() const;
    bool is_u8_ptr() const;
    bool is_symbol(Symbol symbol) const;
    bool is_pseudo_type(PseudoTypeKind kind) const;

    ASTNode *get_ast_node() const;
    DeclBlock *get_decl_block();
};

class Stmt {

private:
    std::variant<
        VarStmt *,
        AssignStmt *,
        CompAssignStmt *,
        SwitchStmt *,
        TryStmt *,
        WhileStmt *,
        ForStmt *,
        LoopStmt *,
        ContinueStmt *,
        BreakStmt *,
        MetaIfStmt *,
        MetaForStmt *,
        ExpandedMetaStmt *,
        Expr *,
        Block *,
        Error *,
        std::nullptr_t>
        kind;

public:
    Stmt() : kind(nullptr) {}

    template <typename T>
    Stmt(T kind) : kind(kind) {}

    template <typename T>
    bool is() const {
        return std::holds_alternative<T *>(kind);
    }

    template <typename T>
    T &as() {
        return *std::get<T *>(kind);
    }

    template <typename T>
    T *match() {
        auto result = std::get_if<T *>(&kind);
        return result ? *result : nullptr;
    }

    template <typename T>
    const T *match() const {
        auto result = std::get_if<T *>(&kind);
        return result ? *result : nullptr;
    }

    operator bool() const { return !std::holds_alternative<std::nullptr_t>(kind); }

    ASTNode *get_ast_node() const;
};

class Decl {

private:
    std::variant<
        FuncDef *,
        FuncDecl *,
        NativeFuncDecl *,
        ConstDef *,
        StructDef *,
        StructField *,
        VarDecl *,
        NativeVarDecl *,
        EnumDef *,
        EnumVariant *,
        UnionDef *,
        UnionCase *,
        ProtoDef *,
        TypeAlias *,
        UseDecl *,
        MetaIfStmt *,
        ExpandedMetaStmt *,
        Error *,
        std::nullptr_t>
        kind;

public:
    Decl() : kind(nullptr) {}

    template <typename T>
    Decl(T kind) : kind(kind) {}

    template <typename T>
    bool is() const {
        return std::holds_alternative<T *>(kind);
    }

    template <typename T>
    T &as() {
        return *std::get<T *>(kind);
    }

    template <typename T>
    const T &as() const {
        return *std::get<T *>(kind);
    }

    template <typename T>
    T *match() {
        auto result = std::get_if<T *>(&kind);
        return result ? *result : nullptr;
    }

    template <typename T>
    const T *match() const {
        auto result = std::get_if<T *>(&kind);
        return result ? *result : nullptr;
    }

    operator bool() const { return !std::holds_alternative<std::nullptr_t>(kind); }

    bool operator==(const Decl &other) const = default;
    bool operator!=(const Decl &other) const = default;
};

class Symbol : public DynamicPointer<
                   Module,         // 1
                   FuncDef,        // 2
                   FuncDecl,       // 3
                   NativeFuncDecl, // 4
                   ConstDef,       // 5
                   StructDef,      // 6
                   StructField,    // 7
                   VarDecl,        // 8
                   NativeVarDecl,  // 9
                   EnumDef,        // 10
                   EnumVariant,    // 11
                   UnionDef,       // 12
                   UnionCase,      // 13
                   ProtoDef,       // 14
                   TypeAlias,      // 15
                   UseIdent,       // 16
                   UseRebind,      // 17
                   Local,          // 18
                   Param,          // 19
                   OverloadSet,    // 20
                   DefaultMethod,  // 21
                   GenericParam,   // 22
                   GuardedSymbol   // 23
                   > {
public:
    Symbol() : DynamicPointer() {}

    template <typename T>
    Symbol(T value) : DynamicPointer(value) {}

    const Ident &get_ident() const;
    Ident &get_ident();
    std::string_view get_name() const;
    std::string get_qualified_name() const;
    Symbol get_parent() const;
    Module &find_mod() const;
    Expr get_type();
    ExprCategory get_category() const;
    Symbol resolve() const;
    const SymbolTable *get_symbol_table() const;
    SymbolTable *get_symbol_table();
    const DeclBlock *get_decl_block() const;
    DeclBlock *get_decl_block();
    std::span<GenericParam *> get_generic_params() const;
};

class UseItem : public DynamicPointer<UseIdent, UseRebind, UseDotExpr, UseList, Error> {

public:
    UseItem() : DynamicPointer() {}

    template <typename T>
    UseItem(T value) : DynamicPointer(value) {}

    Symbol symbol() const;
};

enum class SemaStage {
    NAME,
    INTERFACE,
    BODY,
    RESOURCES,
};

struct DeclBlock {
    ASTNode *ast_node;
    std::vector<Decl> decls;
    SymbolTable *symbol_table;

    // HACK: Only used by functions generated by closures.
    std::vector<FuncDef *> shadow_funcs;
};

enum class Ownership {
    OWNED,
    MOVED,
    MOVED_COND,
    INIT_COND,
};

struct Resource {
    Expr type;
    bool has_deinit;
    Ownership ownership;
    std::vector<Resource> sub_resources;

    unsigned field_index;
};

struct Block {
    ASTNode *ast_node;
    std::vector<Stmt> stmts;
    SymbolTable *symbol_table;
    std::vector<std::pair<Symbol, Resource>> resources;
};

struct SymbolTable {
    SymbolTable *parent;
    std::unordered_map<std::string_view, Symbol> symbols;
    std::vector<Symbol> local_symbols_ordered;
    std::unordered_map<std::string_view, unsigned> guarded_scopes;

    void insert_decl(std::string_view name, Symbol symbol);
    void insert_local(std::string_view name, Symbol symbol);

    Symbol look_up(std::string_view name) const;
    Symbol look_up_local(std::string_view name) const;
};

struct OverloadSet {
    std::vector<FuncDef *> func_defs;
};

struct DefaultMethod {
    sir::Symbol def;
    sir::Expr type;
};

struct GuardedSymbol {
    typedef utils::TruthTable<Expr> TruthTable;

    struct Variant {
        TruthTable truth_table;
        Symbol symbol;
    };

    std::vector<Variant> variants;
};

struct RawAttribute {
    ASTNode *ast_node;
    std::string_view name;
    std::string_view value;
};

struct Attributes {
    enum class Layout : std::uint8_t {
        DEFAULT,
        PACKED,
        OVERLAPPING,
        C,
    };

    std::span<RawAttribute> raw_attrs;
    bool exposed = false;
    bool dllexport = false;
    bool test = false;
    std::optional<std::string> link_name = {};
    bool unmanaged = false;
    bool byval = false;
    std::optional<Layout> layout = {};
    bool c_variadic = false;
    bool never_inline = false;
};

struct Ident {
    ASTNode *ast_node;
    std::string_view value;

    bool is_error_token() const { return value == ERROR_TOKEN_VALUE; }
    bool is_completion_token() const { return value == COMPLETION_TOKEN_VALUE; }

    bool operator==(const Ident &other) const { return value == other.value; }
    bool operator!=(const Ident &other) const { return !(*this == other); }
};

struct Param {
    ASTNode *ast_node;
    Ident name;
    Expr type;
    Attributes *attrs = nullptr;

    bool is_self() const { return name.value == "self"; }

    bool operator==(const Param &other) const { return type == other.type; }
    bool operator!=(const Param &other) const { return !(*this == other); }
};

enum class GenericParamKind {
    TYPE,
    SEQUENCE,
};

struct TypeConstraint {
    enum class Kind {
        INTERSECTION,
        UNION,
    };

    Kind kind;
    std::span<Expr> components;
};

struct GenericParam {
    ASTNode *ast_node;
    Ident ident;
    GenericParamKind kind;
    TypeConstraint constraint;
};

struct TypeNarrowing {
    GenericParam *generic_param;
    Expr constraint;
};

struct ConcreteSymbol {
    Symbol def;
    std::span<Expr> generic_args;

    bool is_specialization() const { return !generic_args.empty(); }

    bool operator==(const ConcreteSymbol &other) const {
        return def == other.def && utils::equal(generic_args, other.generic_args);
    }

    bool operator!=(const ConcreteSymbol &other) const { return !(*this == other); }
};

struct FuncType {
    ASTNode *ast_node;
    std::span<Param> params;
    Expr return_type;

    bool is_func_method() const { return params.size() > 0 && params[0].is_self(); }
};

struct Local {
    Ident name;
    Expr type;
    Attributes *attrs = nullptr;
};

struct IntLiteral {
    ASTNode *ast_node;
    Expr type;
    LargeInt value;
};

struct FPLiteral {
    ASTNode *ast_node;
    Expr type;
    double value;
};

struct BoolLiteral {
    ASTNode *ast_node;
    Expr type;
    bool value;
};

struct CharLiteral {
    ASTNode *ast_node;
    Expr type;
    unsigned value;
};

struct NullLiteral {
    ASTNode *ast_node;
    Expr type;
};

struct NoneLiteral {
    ASTNode *ast_node;
    Expr type;
};

struct UndefinedLiteral {
    ASTNode *ast_node;
    Expr type;
};

struct ArrayLiteral {
    ASTNode *ast_node;
    Expr type;
    std::span<Expr> values;
};

struct StringLiteral {
    ASTNode *ast_node;
    Expr type;
    std::string_view value;
};

struct StructLiteralEntry {
    Ident ident;
    Expr value;
    StructField *field;
};

struct StructLiteral {
    ASTNode *ast_node;
    Expr type;
    std::span<StructLiteralEntry> entries;
};

struct UnionCaseLiteral {
    ASTNode *ast_node;
    Expr type;
    std::span<Expr> args;
};

struct MapLiteralEntry {
    Expr key;
    Expr value;
};

struct MapLiteral {
    ASTNode *ast_node;
    Expr type;
    std::span<MapLiteralEntry> entries;
};

struct ClosureLiteral {
    ASTNode *ast_node;
    Expr type;
    FuncType func_type;
    Block *block;
};

struct SymbolExpr {
    ASTNode *ast_node;
    Expr type;
    Symbol symbol;
};

enum class BinaryOp {
    ADD,
    SUB,
    MUL,
    DIV,
    MOD,
    BIT_AND,
    BIT_OR,
    BIT_XOR,
    SHL,
    SHR,
    EQ,
    NE,
    GT,
    LT,
    GE,
    LE,
    AND,
    OR,
};

struct BinaryExpr {
    ASTNode *ast_node;
    Expr type;
    BinaryOp op;
    Expr lhs;
    Expr rhs;

    bool is_arithmetic_op();
    bool is_bitwise_op();
    bool is_numeric_op();
    bool is_comparison_op();
    bool is_logical_op();
};

enum class UnaryOp {
    NEG,
    BIT_NOT,
    ADDR,
    DEREF,
    NOT,
    REF,
    REF_MUT,
    SHARE,
};

struct UnaryExpr {
    ASTNode *ast_node;
    Expr type;
    UnaryOp op;
    Expr value;
};

struct CastExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
};

struct IndexExpr {
    ASTNode *ast_node;
    Expr type;
    Expr base;
    Expr index;
};

struct CallExpr {
    ASTNode *ast_node;
    Expr type;
    Expr callee;
    std::span<Expr> args;
};

struct FieldExpr {
    ASTNode *ast_node;
    Expr type;
    Expr base;
    unsigned field_index;
};

struct RangeExpr {
    ASTNode *ast_node;
    Expr lhs;
    Expr rhs;
};

struct IfCondBranch {
    ASTNode *ast_node;
    Expr condition;
    Block *block;
};

struct IfElseBranch {
    ASTNode *ast_node;
    Block *block;
};

struct IfExpr {
    ASTNode *ast_node;
    Expr type;
    std::span<IfCondBranch> cond_branches;
    std::optional<IfElseBranch> else_branch;
};

struct ReturnExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
};

struct TryExceptBranch {
    ASTNode *ast_node;
    Local local;
    Block *block;
};

struct TryElseBranch {
    ASTNode *ast_node;
    Block *block;
};

struct TryExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
    std::optional<TryExceptBranch> except_branch;
    std::optional<TryElseBranch> else_branch;
    Expr return_type;
};

struct TupleExpr {
    ASTNode *ast_node;
    Expr type;
    std::span<Expr> exprs;

    ExprCategory get_category() const;
};

struct CoercionExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
};

struct SpecializeExpr {
    ASTNode *ast_node;
    Expr type;
    Symbol symbol;
    std::span<Expr> args;
};

enum class Primitive {
    I8,
    I16,
    I32,
    I64,
    U8,
    U16,
    U32,
    U64,
    USIZE,
    F32,
    F64,
    BOOL,
    CHAR,
    ADDR,
    VOID,
};

struct PrimitiveType {
    ASTNode *ast_node;
    Primitive primitive;
};

struct PointerType {
    ASTNode *ast_node;
    Expr base_type;
};

struct StaticArrayType {
    ASTNode *ast_node;
    Expr base_type;
    Expr length;
};

struct OptionalType {
    ASTNode *ast_node;
    Expr base_type;
};

struct ResultType {
    ASTNode *ast_node;
    Expr value_type;
    Expr error_type;
};

struct ArrayType {
    ASTNode *ast_node;
    Expr base_type;
};

struct MapType {
    ASTNode *ast_node;
    Expr key_type;
    Expr value_type;
};

struct ClosureType {
    ASTNode *ast_node;
    FuncType func_type;
    StructDef *underlying_struct;
};

struct ReferenceType {
    ASTNode *ast_node;
    bool mut;
    Expr base_type;
};

struct NeverType {
    ASTNode *ast_node;
};

struct IdentExpr {
    ASTNode *ast_node;
    std::string_view value;

    bool is_completion_token() const { return value == COMPLETION_TOKEN_VALUE; }
};

struct StarExpr {
    ASTNode *ast_node;
    Expr value;
};

struct BracketExpr {
    ASTNode *ast_node;
    Expr lhs;
    std::span<Expr> rhs;
};

struct DotExpr {
    ASTNode *ast_node;
    Expr lhs;
    Ident rhs;

    ExprCategory get_category() const;
};

enum class PseudoTypeKind {
    INT_LITERAL,
    FP_LITERAL,
    CHAR_LITERAL,
    NULL_LITERAL,
    NONE_LITERAL,
    UNDEFINED_LITERAL,
    STRING_LITERAL,
    ARRAY_LITERAL,
    MAP_LITERAL,
    SELF_TYPE,
};

struct PseudoType {
    ASTNode *ast_node;
    PseudoTypeKind kind;

    bool is_number();
    bool is_struct_by_default() const;
};

struct MetaAccess {
    ASTNode *ast_node;
    Expr expr;
};

struct MetaFieldExpr {
    ASTNode *ast_node;
    Expr type;
    Expr base;
    Ident field;
};

struct MetaCallExpr {
    ASTNode *ast_node;
    Expr type;
    Expr callee;
    std::span<Expr> args;
};

struct InitExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
    Resource *resource;
};

struct MoveExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
    Resource *resource;
};

struct DeinitExpr {
    ASTNode *ast_node;
    Expr type;
    Expr value;
    Resource *resource;
};

struct TypeCheckExpr {
    ASTNode *ast_node;
    Expr type;
    Expr type_to_check;
    Expr constraint;
};

enum class Builtin {
    ATOMIC_LOAD,
    ATOMIC_STORE,
    ATOMIC_SWAP,
    ATOMIC_CMPSWAP,
    ATOMIC_ADD,
    ATOMIC_SUB,
    ATOMIC_AND,
    ATOMIC_OR,
    ATOMIC_XOR,
    FRAME_ADDRESS,
};

struct BuiltinExpr {
    ASTNode *ast_node;
    Expr type;
    Builtin builtin;
    std::span<sir::Expr> args;
};

struct PlaceholderExpr {
    struct GenericMethod {
        GenericParam *param;
        ProtoDef *proto_def;
        std::string_view symbol_name;
    };

    struct BinaryExpr {
        BinaryOp op;
        Expr lhs;
        Expr rhs;
    };

    struct UnaryExpr {
        UnaryOp op;
        Expr value;
    };

    typedef std::variant<GenericMethod, BinaryExpr, UnaryExpr> Kind;

    ASTNode *ast_node;
    Expr type;
    Kind kind;
};

struct VarStmt {
    ASTNode *ast_node;
    Local local;
    Expr value;
};

struct AssignStmt {
    ASTNode *ast_node;
    Expr lhs;
    Expr rhs;
};

struct CompAssignStmt {
    ASTNode *ast_node;
    BinaryOp op;
    Expr lhs;
    Expr rhs;
};

struct SwitchCaseBranch {
    ASTNode *ast_node;
    Local local;
    Block *block;
};

struct SwitchStmt {
    ASTNode *ast_node;
    Expr value;
    std::span<SwitchCaseBranch> case_branches;
};

struct TrySuccessBranch {
    ASTNode *ast_node;
    Ident ident;
    Expr expr;
    Block *block;
};

struct TryStmt {
    ASTNode *ast_node;
    TrySuccessBranch success_branch;
    std::optional<TryExceptBranch> except_branch;
    std::optional<TryElseBranch> else_branch;
};

struct WhileStmt {
    ASTNode *ast_node;
    Expr condition;
    Block *block;
};

enum class IterKind {
    MOVE,
    REF,
    MUT,
};

struct ForStmt {
    ASTNode *ast_node;
    IterKind iter_kind;
    Ident ident;
    Expr range;
    Block *block;
};

struct LoopStmt {
    ASTNode *ast_node;
    Expr condition;
    Block *block;
    Block *latch;
};

struct ContinueStmt {
    ASTNode *ast_node;
};

struct BreakStmt {
    ASTNode *ast_node;
};

struct MetaIfCondBranch {
    ASTNode *ast_node;
    Expr condition;
    MetaBlock block;
};

struct MetaIfElseBranch {
    ASTNode *ast_node;
    MetaBlock block;
};

struct MetaIfStmt {
    ASTNode *ast_node;
    std::span<MetaIfCondBranch> cond_branches;
    std::optional<MetaIfElseBranch> else_branch;
};

struct MetaForStmt {
    ASTNode *ast_node;
    Local local;
    Expr range;
    MetaBlock block;
    GenericParam *generic_param;
};

struct ExpandedMetaStmt {};

struct FuncDef {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    FuncType type;
    Block block;
    Attributes *attrs = nullptr;
    std::span<GenericParam *> generic_params;
    SemaStage stage;

    Module &find_mod() const;
    bool is_generic() const { return !generic_params.empty(); }
    bool is_main() const { return ident.value == "main"; }
    bool is_method() const { return type.is_func_method(); }
};

struct FuncDecl {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    FuncType type;
    std::span<GenericParam *> generic_params;
    SemaStage stage;

    bool is_generic() const { return !generic_params.empty(); }
    bool is_method() const { return type.is_func_method(); }
};

struct NativeFuncDecl {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    FuncType type;
    Attributes *attrs = nullptr;
    SemaStage stage;
};

struct ConstDef {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    Expr type;
    Expr value;
    SemaStage stage;
};

struct StructDef {
    enum class Role {
        NONE,
        OPTIONAL,
        RESULT,
        SHARED,
    };

    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    DeclBlock block;
    Role role;
    std::vector<StructField *> fields;
    std::vector<Expr> impls;
    Attributes *attrs = nullptr;
    std::span<GenericParam *> generic_params;
    SemaStage stage;

    Module &find_mod() const;
    StructField *find_field(std::string_view name) const;
    bool has_impl_for(Concrete<ProtoDef> concrete_proto) const;
    bool has_impl_for(const ProtoDef &proto_def) const;
    Attributes::Layout get_layout() const;
    bool is_generic() const { return !generic_params.empty(); }
};

struct StructField {
    ASTNode *ast_node;
    Ident ident;
    Expr type;
    Attributes *attrs = nullptr;
    unsigned index;
};

struct VarDecl {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    Expr type;
    Expr value;
    Attributes *attrs = nullptr;
    SemaStage stage;
};

struct NativeVarDecl {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    Expr type;
    Attributes *attrs = nullptr;
    SemaStage stage;
};

struct EnumDef {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    DeclBlock block;
    std::vector<EnumVariant *> variants;
    SemaStage stage;
};

struct EnumVariant {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    Expr type;
    Expr value;
    SemaStage stage;
};

struct UnionDef {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    DeclBlock block;
    std::vector<UnionCase *> cases;
    SemaStage stage;

    unsigned get_index(const UnionCase &case_) const;
};

struct UnionCaseField {
    ASTNode *ast_node;
    Ident ident;
    Expr type;
};

struct UnionCase {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    std::vector<UnionCaseField> fields;
    SemaStage stage;

    std::optional<unsigned> find_field(std::string_view name) const;
};

struct ProtoDef {
    enum class Role {
        NONE,
        COMPARE,
        ORDER,
        ADD,
        SUB,
        MUL,
        DIV,
        MOD,
        BIT_AND,
        BIT_OR,
        BIT_XOR,
        SHL,
        SHR,
        AND,
        OR,
        NEG,
        BIT_NOT,
        COPY,
    };

    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    DeclBlock block;
    Role role;
    std::vector<ProtoFuncDecl> func_decls;
    std::span<GenericParam *> generic_params;
    SemaStage stage;

    std::optional<unsigned> find_method(std::string_view name) const;
    bool is_generic() const { return !generic_params.empty(); }
};

struct ProtoFuncDecl {
    Decl decl;

    ASTNode *get_ast_node() const;
    const Ident &get_ident() const;
    Symbol get_parent() const;
    FuncType &get_type();
};

struct TypeAlias {
    ASTNode *ast_node;
    Ident ident;
    Symbol parent;
    Expr type;
    std::span<GenericParam *> generic_params;
    SymbolTable *symbol_table;
    SemaStage stage;

    bool is_generic() const { return !generic_params.empty(); }
};

struct UseDecl {
    ASTNode *ast_node;
    Symbol parent;
    UseItem root_item;
};

struct UseIdent {
    Ident ident;
    UseDecl parent;
    Symbol symbol;
    SemaStage stage;

    bool is_completion_token() const { return ident.is_completion_token(); }
};

struct UseRebind {
    ASTNode *ast_node;
    Ident target_ident;
    Ident local_ident;
    UseDecl parent;
    Symbol symbol;
    SemaStage stage;
};

struct UseDotExpr {
    ASTNode *ast_node;
    UseItem lhs;
    UseItem rhs;
};

struct UseList {
    ASTNode *ast_node;
    std::span<UseItem> items;
};

struct Error {
    ASTNode *ast_node;
};

struct Module {
    utils::Arena trivial_arena{2048};
    utils::StringArena<512> string_arena;

    utils::TypedArena<DeclBlock> decl_block_arena;
    utils::TypedArena<FuncDef> func_def_arena;
    utils::TypedArena<StructDef> struct_def_arena;
    utils::TypedArena<EnumDef> enum_def_arena;
    utils::TypedArena<UnionDef> union_def_arena;
    utils::TypedArena<UnionCase> union_case_arena;
    utils::TypedArena<ProtoDef> proto_def_arena;
    utils::TypedArena<Block> block_arena;
    utils::TypedArena<SymbolTable> symbol_table_arena;
    utils::TypedArena<OverloadSet> overload_set_arena;
    utils::TypedArena<GuardedSymbol> guarded_symbol_arena;
    utils::TypedArena<Attributes> attributes_arena;
    utils::TypedArena<Resource> resource_arena;

    ModulePath path;
    DeclBlock block;
    SemaStage stage;

    template <typename T>
    T *create(T value) {
        return trivial_arena.create<T>(value);
    }

    template <typename T>
    std::span<T> allocate_array(unsigned length) {
        return trivial_arena.allocate_array<T>(length);
    }

    template <typename T>
    std::span<T> create_array(std::span<T> values) {
        return trivial_arena.create_array<T>(std::move(values));
    }

    template <typename T>
    std::span<T> create_array(std::initializer_list<T> values) {
        return trivial_arena.create_array<T>(std::move(values));
    }

    std::string_view create_string(std::string_view value) { return string_arena.store(value); }
};

template <>
DeclBlock *Module::create(DeclBlock value);

template <>
FuncDef *Module::create(FuncDef value);

template <>
StructDef *Module::create(StructDef value);

template <>
EnumDef *Module::create(EnumDef value);

template <>
UnionDef *Module::create(UnionDef value);

template <>
UnionCase *Module::create(UnionCase value);

template <>
ProtoDef *Module::create(ProtoDef value);

template <>
Block *Module::create(Block value);

template <>
SymbolTable *Module::create(SymbolTable value);

template <>
OverloadSet *Module::create(OverloadSet value);

template <>
GuardedSymbol *Module::create(GuardedSymbol value);

template <>
Attributes *Module::create(Attributes value);

template <>
Resource *Module::create(Resource value);

struct Unit {
    utils::TypedArena<Module> mod_arena;
    std::vector<Module *> mods;
    std::unordered_map<ModulePath, Module *> mods_by_path;

    Module *create_mod() { return mod_arena.create(); }
};

template <typename T>
bool Expr::is_symbol() const {
    if (auto symbol_expr = match<SymbolExpr>()) {
        return symbol_expr->symbol.match<T>();
    } else {
        return false;
    }
}

template <typename T>
T &Expr::as_symbol() {
    return as<SymbolExpr>().symbol.as<T>();
}

template <typename T>
const T &Expr::as_symbol() const {
    return as<SymbolExpr>().symbol.as<T>();
}

template <typename T>
Concrete<T> Expr::as_concrete() const {
    return *match_concrete<T>();
}

template <typename T>
T *Expr::match_symbol() {
    if (auto symbol_expr = match<SymbolExpr>()) {
        return symbol_expr->symbol.match<T>();
    } else {
        return nullptr;
    }
}

template <typename T>
const T *Expr::match_symbol() const {
    if (auto symbol_expr = match<SymbolExpr>()) {
        return symbol_expr->symbol.match<T>();
    } else {
        return nullptr;
    }
}

template <typename T>
std::optional<Concrete<T>> Expr::match_concrete() const {
    if (auto symbol = match_symbol<T>()) {
        return Concrete<T>{.def = const_cast<T *>(symbol), .generic_args{}};
    } else if (auto specialize_expr = match<SpecializeExpr>()) {
        if (auto symbol = specialize_expr->symbol.match<T>()) {
            return Concrete<T>{.def = const_cast<T *>(symbol), .generic_args = specialize_expr->args};
        } else {
            return {};
        }
    } else {
        return {};
    }
}

template <typename T>
std::optional<Concrete<T>> Expr::match_specialization() {
    if (auto specialize_expr = match<SpecializeExpr>()) {
        if (auto symbol = specialize_expr->symbol.match<T>()) {
            return Concrete<T>{
                .def = symbol,
                .generic_args = specialize_expr->args,
            };
        } else {
            return {};
        }
    } else {
        return {};
    }
}

template <typename T>
std::optional<Concrete<T>> Expr::match_specialization(T &symbol) {
    if (auto specialize_expr = match<SpecializeExpr>()) {
        if (specialize_expr->symbol == &symbol) {
            return Concrete<T>{
                .def = &symbol,
                .generic_args = specialize_expr->args,
            };
        } else {
            return {};
        }
    } else {
        return {};
    }
}

std::strong_ordering operator<=>(const SemaStage &lhs, const SemaStage &rhs);

} // namespace banjo::sir

template <>
struct std::hash<banjo::sir::Symbol> {
    std::size_t operator()(const banjo::sir::Symbol &symbol) const noexcept { return symbol.compute_hash(); }
};

#endif
