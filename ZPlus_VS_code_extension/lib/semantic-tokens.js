"use strict";

const tokenTypes = ["function", "parameter", "variable", "type", "struct", "class", "enum", "enumMember", "property", "namespace", "builtin"];
const tokenModifiers = ["declaration", "readonly", "defaultLibrary"];
const builtinFunctions = new Set(["say", "printz", "printm"]);
const builtinTypes = new Set(["int", "number", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "isize", "usize", "string", "char", "character", "boolean", "bool", "void"]);

function tokenizeIdentifiers(source) {
    const tokens = [];
    let i = 0;
    while (i < source.length) {
        const c = source[i];
        if (/\s/.test(c)) { i++; continue; }
        if (c === "/" && source[i + 1] === "/") { while (i < source.length && source[i] !== "\n") i++; continue; }
        if (c === "/" && source[i + 1] === "*") {
            i += 2;
            while (i < source.length && !(source[i] === "*" && source[i + 1] === "/")) i++;
            i = Math.min(source.length, i + 2); continue;
        }
        if (c === '"' || c === "'") {
            const quote = c; i++;
            while (i < source.length) {
                if (source[i] === "\\") { i += 2; continue; }
                if (source[i++] === quote) break;
            }
            continue;
        }
        if (/[A-Za-z_]/.test(c)) {
            const start = i++;
            while (i < source.length && /[A-Za-z0-9_]/.test(source[i])) i++;
            tokens.push({ text: source.slice(start, i), start, end: i });
            continue;
        }
        if (c === "=" && source[i + 1] === ">") { tokens.push({ text: "=>", start: i, end: i + 2 }); i += 2; continue; }
        tokens.push({ text: c, start: i, end: i + 1 }); i++;
    }
    return tokens;
}

function classifyIdentifiers(source) {
    const tokens = tokenizeIdentifiers(source);
    const roles = new Map();
    const set = (token, type, modifiers = []) => roles.set(token.start, { ...token, type, modifiers });
    const declarations = new Set(["fn", "let", "const", "struct", "class", "enum", "namespace"]);
    const keywords = new Set(["fn", "let", "const", "struct", "class", "enum", "namespace", "use", "import", "export", "pub", "return", "if", "else", "while", "for", "repeat", "switch", "case", "default", "start", "stop", "end", "try", "catch", "throw", "defer", "extern", "unsafe", "public", "private", "protected", "this", "as", "is", "and", "or", "not", "true", "false", "null", "nullptr"]);
    for (let i = 0; i < tokens.length; i++) {
        const token = tokens[i], previous = tokens[i - 1], next = tokens[i + 1];
        if (previous && declarations.has(previous.text)) {
            const type = previous.text === "fn" ? "function" : previous.text === "let" || previous.text === "const" ? "variable" : previous.text;
            set(token, type, ["declaration"]); continue;
        }
        if (builtinTypes.has(token.text)) { set(token, "type", ["defaultLibrary"]); continue; }
        if (builtinFunctions.has(token.text) && next && next.text === "(") { set(token, "builtin", ["defaultLibrary"]); continue; }
        if (previous && previous.text === "as") { set(token, "type"); continue; }
        if (previous && previous.text === "use") { set(token, "namespace"); continue; }
        if (keywords.has(token.text)) continue;
        if (previous && previous.text === ".") { set(token, next && next.text === "(" ? "function" : "property"); continue; }
        if (next && next.text === "(") { set(token, "function"); continue; }
        if (previous && (previous.text === ":" || previous.text === "->")) { set(token, "type"); continue; }
        if (next && next.text === ":") { set(token, "parameter"); continue; }
        if (previous && previous.text === "case") { set(token, "enumMember"); continue; }
        set(token, "variable");
    }
    return [...roles.values()].sort((a, b) => a.start - b.start);
}

function semanticTokenData(source) {
    const types = new Map(tokenTypes.map((name, index) => [name, index]));
    const modifiers = new Map(tokenModifiers.map((name, index) => [name, index]));
    const result = [];
    let previousLine = 0, previousCharacter = 0, offset = 0;
    for (const token of classifyIdentifiers(source)) {
        let line = previousLine, character = previousCharacter;
        for (; offset < token.start; offset++) {
            if (source[offset] === "\n") { line++; character = 0; }
            else character++;
        }
        let bits = 0;
        for (const modifier of token.modifiers) bits |= 1 << modifiers.get(modifier);
        result.push(line - previousLine, line === previousLine ? character - previousCharacter : character,
            token.end - token.start, types.get(token.type), bits);
        previousLine = line; previousCharacter = character + token.end - token.start;
        offset = token.end;
    }
    return result;
}

function compilerTokenData(info) {
    if (!info || ![1, 2].includes(info.protocolVersion) || !Array.isArray(info.symbols) || !Array.isArray(info.references)) {
        return [];
    }
    const symbols = new Map(info.symbols.map(symbol => [symbol.id, symbol]));
    const items = [];
    const add = (name, kind, line, column, declaration) => {
        if (!name || !Number.isInteger(line) || !Number.isInteger(column) || line < 1 || column < 1) return;
        const type = kind === "function" ? "function" : kind === "parameter" ? "parameter"
            : kind === "struct" ? "struct" : kind === "class" ? "class" : kind === "enum" ? "enum"
                : kind === "enumMember" ? "enumMember" : kind === "field" ? "property"
                    : kind === "namespace" ? "namespace" : "variable";
        items.push({ line: line - 1, character: column - 1, length: name.length, type,
            modifiers: declaration ? ["declaration"] : [] });
    };
    for (const symbol of info.symbols) add(symbol.name, symbol.kind, symbol.line, symbol.column, true);
    for (const reference of info.references) {
        const symbol = symbols.get(reference.symbolId);
        if (symbol) add(reference.name, symbol.kind, reference.line, reference.column, false);
    }
    items.sort((a, b) => a.line - b.line || a.character - b.character);
    const result = [];
    let previousLine = 0, previousCharacter = 0;
    for (const item of items) {
        const typeIndex = tokenTypes.indexOf(item.type);
        if (typeIndex < 0) continue;
        let bits = 0;
        for (const modifier of item.modifiers) bits |= 1 << tokenModifiers.indexOf(modifier);
        result.push(item.line - previousLine,
            item.line === previousLine ? item.character - previousCharacter : item.character,
            item.length, typeIndex, bits);
        previousLine = item.line; previousCharacter = item.character;
    }
    return result;
}

module.exports = { tokenTypes, tokenModifiers, tokenizeIdentifiers, classifyIdentifiers, semanticTokenData, compilerTokenData };
