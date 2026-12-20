-- Policy for check-optional-access: what dereferences an optional, what counts as a check, and what empties it.
--
-- Types come from `project:typeOf`, control flow from `project:flowOf`. This file only decides which
-- statements and branches establish "the optional is engaged" (gen) and which destroy it (kill); the flow
-- engine answers whether every path to an access passes a gen after its last kill.
local M = {}

M.defaultCheckMacros = "assert,ASSERT,CHECK,REQUIRE,BOOST_ASSERT"
M.defaultNotEqualMacros = ""
M.defaultFalseMacros = ""
M.defaultLazyMessageMacros = ""
M.defaultExitCalls = "Throw,LogicError,Rethrow,rethrow,abort,terminate,exit,_Exit,quick_exit,UNREACHABLE,FAIL"
M.defaultTypes = "std::optional"

local function list(text)
    local set, items = {}, {}
    for item in text:gmatch("[^,%s]+") do
        set[item], items[#items + 1] = true, item
    end
    return set, items
end

local function isNullopt(text) return text == "std::nullopt" or text == "nullopt" or text == "{}" end

local Checker = {}
Checker.__index = Checker

-- Options as the spell receives them; omitted ones take the defaults above.
function M.checker(project, options)
    local self = setmetatable({ project = project }, Checker)
    self.checkMacros = list(options.checkMacros or M.defaultCheckMacros)
    self.notEqualMacros = list(options.notEqualMacros or M.defaultNotEqualMacros)
    self.falseMacros = list(options.falseMacros or M.defaultFalseMacros)
    self.lazyMessageMacros = list(options.lazyMessageMacros or M.defaultLazyMessageMacros)
    self.typeSet, self.types = list(options.types or M.defaultTypes)
    self.accessorPairs = options.accessorPairs ~= false
    self.crossLambdas = options.crossLambdas ~= false
    self.priorDerefs = options.priorDeref ~= false
    self.memberCalls = options.memberCalls ~= false
    local _, exits = list(options.exitCalls or M.defaultExitCalls)
    project:replaceFlowPolicy(exits, {})
    return self
end

function Checker:key(node) return node:key(self.source) end

function Checker:isOptional(node)
    local t = self.project:typeOf(node, { byName = true })
    return t ~= nil and t.pointers == 0 and self.typeSet[t.name] == true
end

-- Conditions -----------------------------------------------------------------------------------------

-- The initializer of a local bool used as a condition, so `ok` in `if (ok)` stands for its value.
function Checker:boolAlias(c)
    if c:type() ~= "identifier" then return nil end
    local decl = self.project:declarationOf(c)
    if not (decl and decl.kind == "local" and decl.initializer and decl.type and decl.type.name == "bool") then
        return nil
    end
    if decl.type.isConst then return decl.initializer end
    local name = c:text(self.source)
    for _, match in ipairs(decl.node:parent():query("(assignment_expression left: (identifier) @left)"):value()) do
        local at = match.left:startByte()
        if match.left:text(self.source) == name and at > decl.node:endByte() and at < c:startByte() then return nil end
    end
    return decl.initializer
end

local function callee(self, call)
    local fn = call:childByFieldName("function")
    return fn, fn and fn:text(self.source):gsub("%s+", "") or ""
end

-- The optional-specific meaning of an atomic Boolean condition. Boolean structure is handled in C++.
function Checker:conditionAtom(c, keys, truth, wantEmpty)
    local t = c:type()
    local key = self:key(c)
    local alias = self:boolAlias(c)
    if alias then return self:conditionImplies(alias, keys, truth, wantEmpty) end
    if wantEmpty then
        if (keys[key] or self:hasValueCall(c, keys)) and not truth then return "empty" end
        if t == "binary_expression" then
            local op = c:operator(self.source)
            local left, right = c:childByFieldName("left"), c:childByFieldName("right")
            local a, b = self:key(left), self:key(right)
            if
                ((keys[a] and isNullopt(b)) or (keys[b] and isNullopt(a)))
                and ((op == "==" and truth) or (op == "!=" and not truth))
            then
                return "empty"
            end
        end
        return nil
    end
    if truth then
        if t == "declaration" then
            for child in c:eachNamedChild() do
                local id = child:declaredIdentifier()
                if id and keys[id:text(self.source)] then return "if-declaration" end
            end
        end
        if keys[key] then return "condition" end
        if t == "call_expression" then
            local fn, fnText = callee(self, c)
            local args = c:childByFieldName("arguments")
            local first = args and args:namedChild(0)
            if fn and fn:type() == "field_expression" then return self:hasValueCall(c, keys) and "has_value" or nil end
            if first and (self.checkMacros[fnText] or fnText == "bool" or fnText == "static_cast<bool>") then
                local inner = self:positive(first, keys)
                return inner and (self.checkMacros[fnText] and fnText or inner) or nil
            end
            if args and args:namedChildCount() >= 2 and self.notEqualMacros[fnText] then
                local a, b = self:key(args:namedChild(0)), self:key(args:namedChild(1))
                if (keys[a] and isNullopt(b)) or (keys[b] and isNullopt(a)) then return fnText end
            end
        end
    end
    if t == "binary_expression" then
        local op = c:operator(self.source)
        if (truth and op == "!=") or (not truth and op == "==") then
            local left, right = c:childByFieldName("left"), c:childByFieldName("right")
            local a, b = self:key(left), self:key(right)
            if (keys[a] and isNullopt(b)) or (keys[b] and isNullopt(a)) then return op .. " nullopt" end
        end
    end
    return nil
end

function Checker:conditionImplies(c, keys, truth, wantEmpty)
    return c:impliesWhen(
        truth,
        function(atom, value) return self:conditionAtom(atom, keys, value, wantEmpty) end,
        self.source
    )
end

function Checker:positive(c, keys) return self:conditionImplies(c, keys, true, false) end
function Checker:negative(c, keys) return self:conditionImplies(c, keys, false, false) end

-- Is `c` a call `k.has_value()` on a checked expression? `p->has_value()` checks `*p`, not `p`.
function Checker:hasValueCall(c, keys)
    local fn = c:type() == "call_expression" and c:childByFieldName("function")
    if not (fn and fn:type() == "field_expression") then return false end
    local field = fn:childByFieldName("field")
    if not (field and field:text(self.source) == "has_value") then return false end
    local receiver = self:key(fn:childByFieldName("argument"))
    if fn:operator(self.source) == "->" then receiver = "*" .. receiver end
    return keys[receiver] ~= nil
end

-- Does `c` (or its negation) require the optional to be empty?
function Checker:empty(c, keys, negated) return self:conditionImplies(c, keys, not negated, true) ~= nil end

-- Statements ------------------------------------------------------------------------------------------

-- The expression a statement element evaluates, with a gtest `<< "message"` stripped.
local function expressionOf(node, source)
    local expr = node:type() == "expression_statement" and node:namedChild(0) or node
    if not expr then return nil end
    expr = expr:unparen()
    while expr:type() == "binary_expression" and expr:operator(source) == "<<" do
        expr = expr:childByFieldName("left"):unparen()
    end
    return expr
end

function Checker:isCheckStatement(node)
    local expr = expressionOf(node, self.source)
    if not expr or expr:type() ~= "call_expression" then return false end
    local _, fnText = callee(self, expr)
    return self.checkMacros[fnText] or self.notEqualMacros[fnText] or self.falseMacros[fnText] or false
end

-- Does the statement dereference a key unconditionally? A crash there would come before any later use.
function Checker:derefsIn(stmt, keys)
    for key in pairs(keys) do
        for _, access in ipairs(self.accessesByKey[key] or {}) do
            if stmt:contains(access) then
                if access:executesUnconditionallyWithin(stmt, self.source) then return true end
            end
        end
    end
    return false
end

-- What a statement element does to the checked expression: "gen" or "kill", and why.
function Checker:statementEffect(node, keys, prefixes)
    local expr = expressionOf(node, self.source)
    local et = expr and expr:type()
    if et == "call_expression" then
        local fn, fnText = callee(self, expr)
        local reason = self:positive(expr, keys)
        if reason and (self.checkMacros[fnText] or self.notEqualMacros[fnText]) then return "gen", reason end
        local args = expr:childByFieldName("arguments")
        local first = args and args:namedChild(0)
        if first and self.checkMacros[fnText] and self:empty(first, keys, false) then
            return "kill", "expected empty"
        end
        if first and self.falseMacros[fnText] and self:empty(first, keys, true) then return "kill", "expected empty" end
        if fn and fn:type() == "field_expression" and keys[self:key(fn:childByFieldName("argument"))] then
            local name = fn:childByFieldName("field"):text(self.source)
            if name == "emplace" then return "gen", "emplace" end
            if name == "reset" then return "kill", "reset" end
        end
    elseif et == "assignment_expression" then
        local left = self:key(expr:childByFieldName("left"))
        local right = expr:childByFieldName("right")
        if keys[left] then
            if right and not isNullopt(self:key(right)) and not self:isOptional(right) then return "gen", "assigned" end
            return "kill", "reassigned"
        end
        if prefixes[left] then return "kill", "base reassigned" end
    elseif node:type() == "declaration" then
        for key in pairs(keys) do
            local declarator
            for child in node:eachNamedChild() do
                local id = child:declaredIdentifier()
                if id and id:text(self.source) == key then declarator = child end
            end
            if declarator then
                local init = declarator:type() == "init_declarator" and declarator:childByFieldName("value")
                if init and (init:type() == "initializer_list" or init:type() == "argument_list") then
                    init = init:namedChildCount() == 1 and init:namedChild(0) or nil
                end
                if
                    init
                    and not isNullopt(self:key(init))
                    and self.project:typeOf(init)
                    and not self:isOptional(init)
                then
                    return "gen", "initialized"
                end
                if init and self:key(init):find("^std::make_optional") then return "gen", "initialized" end
                return "kill", "declaration"
            end
        end
    end
    return nil
end

-- Does the statement dereference a key unconditionally, so that a later use cannot be the first crash?
function Checker:priorDeref(node, keys)
    local t = node:type()
    return self.priorDerefs
        and (t == "expression_statement" or t == "declaration" or t == "return_statement")
        and self:derefsIn(node, keys)
end

-- Guards ----------------------------------------------------------------------------------------------

-- Keys that stand for the checked expression; a check of `r.hasFoo()` also covers `r.getFoo()` and `r.foo()`.
function Checker:guardKeys(arg)
    local key = self:key(arg)
    local keys = { [key] = key }
    local node = arg:unparen()
    if self.accessorPairs and node:type() == "call_expression" then
        local fn = node:childByFieldName("function")
        local args = node:childByFieldName("arguments")
        if fn and fn:type() == "field_expression" and args then
            local name = fn:childByFieldName("field"):text(self.source)
            local receiver = self:key(fn:childByFieldName("argument")) .. fn:operator(self.source)
            local stem = name:match("^get(%u.*)$") or (name:sub(1, 1):upper() .. name:sub(2))
            local alias = receiver .. "has" .. stem .. self:key(args)
            keys[alias] = alias
        end
    end
    return keys
end

-- `a.b->c` has prefixes `a` and `a.b`; reassigning them invalidates a check of the whole chain.
local function chainPrefixes(key)
    local prefixes, i = {}, 1
    while true do
        local s, e = key:find("[%.%-]>?", i)
        if not s then break end
        if key:sub(s, e) == "." or key:sub(s, e) == "->" then prefixes[key:sub(1, s - 1)] = true end
        i = e + 1
    end
    return prefixes
end

-- `if (a && !opt) return;` guards an access where `a` is known true.
function Checker:conditionalExit(cond, keys, facts)
    local parts = cond:conjuncts(self.source)
    if #parts < 2 then return nil end
    local negated
    for i, part in ipairs(parts) do
        if not negated and self:negative(part, keys) then negated = i end
    end
    if not negated then return nil end
    for i, part in ipairs(parts) do
        if i ~= negated and not self:implied(part, facts) then return nil end
    end
    return "early exit on conjunction"
end

-- Is condition `c` known true from the facts at the access? `a || b` is when either side is.
function Checker:implied(c, facts)
    c = c:unparen()
    if facts[self:key(c)] then return true end
    local op = c:type() == "binary_expression" and c:operator(self.source)
    if op == "||" or op == "or" then
        return self:implied(c:childByFieldName("left"), facts) or self:implied(c:childByFieldName("right"), facts)
    end
    return false
end

-- Is the access checked? Returns the reason and the guarding node, or nil.
function Checker:findGuard(at, arg, kind)
    local keys = self:guardKeys(arg)
    local prefixes = chainPrefixes(self:key(arg))
    local unstable = self:key(arg):find("%(") ~= nil
    local memberOf = kind == "member" and self.memberCalls
    local flow = self.project:flowOf(at)
    if not flow then return nil end

    -- Checks inside the access's own expression: `opt && *opt`, `opt ? *opt : x`, lazy macro messages.
    local facts = {}
    for _, condition in ipairs(flow:conditionsAt(at)) do
        local k = condition.kind
        if k == "&&" or k == "||" or k == "?:" then
            local reason = condition.value and self:positive(condition.node, keys)
                or (not condition.value and self:negative(condition.node, keys))
            if reason then return reason, condition.node end
        end
        if condition.value then
            for _, part in ipairs(condition.node:conjuncts(self.source)) do
                facts[self:key(part)] = true
            end
        end
    end
    local child = at
    for parent in at:eachAncestor() do
        if parent:type() == "argument_list" and parent:namedChild(0) ~= child then
            local call = parent:parent()
            local _, fnText = callee(self, call)
            if
                call:type() == "call_expression"
                and self.lazyMessageMacros[fnText]
                and self:negative(parent:namedChild(0), keys)
            then
                return fnText .. " message", call
            end
        end
        if parent:type():find("statement$") or parent:type() == "declaration" then break end
        child = parent
    end

    local function classify(node, elementKind, value)
        if value ~= nil then
            local reason = value and self:positive(node, keys) or (not value and self:negative(node, keys))
            if reason then return "gen", reason end
            if self:empty(node, keys, not value) then return "kill", "expected empty" end
            if value == false then
                local why = self:conditionalExit(node, keys, facts)
                if why then return "gen", why end
            end
            return nil
        end
        if elementKind == "condition" then
            if memberOf and node:type() ~= "for_range_loop" and self.project:mutatesThis(node) then return "kill" end
            return nil
        end
        local effect, why = self:statementEffect(node, keys, prefixes)
        if effect then return effect, why end
        -- A member call in the statement runs after its arguments' dereferences, so it wins.
        if memberOf and self.project:mutatesThis(node) then return "kill", "member call" end
        if self:priorDeref(node, keys) then return "gen", "dereferenced earlier" end
        if unstable and not self:isCheckStatement(node) then return "kill", "call between" end
        return nil
    end

    local status, gens = flow:holds(at, classify)
    if status == "unreachable" then return "unreachable", at end
    if status == "guarded" then
        if #gens == 1 then return gens[1].reason, gens[1].node end
        return "set on every branch", gens[1] and gens[1].node
    end
    if status == "entry" and self.crossLambdas then
        local fn = flow:functionNode()
        if fn:type() == "lambda_expression" then return self:findGuard(fn, arg, kind) end
    end
    return nil
end

-- Analysis --------------------------------------------------------------------------------------------

-- One query with a pattern per access form, so the tree is walked once.
local accessQuery = table.concat({
    "(pointer_expression argument: (_) @arg) @access",
    "(field_expression argument: (_) @arg) @access",
    "(call_expression function: (field_expression argument: (_) @arg field: (field_identifier) @field)"
        .. " arguments: (argument_list) @args) @access",
}, "\n")

function Checker:kindOf(arg)
    local node = arg:unparen()
    local t = node:type()
    if t == "identifier" then
        local decl = self.project:declarationOf(node)
        local kind = decl and decl.kind
        if kind == "field" then return "member" end
        if kind == "global" then return "global" end
        if kind then return "local" end
        return "member"
    elseif t == "field_expression" then
        return node:childByFieldName("argument"):unparen():type() == "this" and "member" or "field"
    elseif t == "conditional_expression" then
        return self:kindOf(node:childByFieldName("consequence"))
    end
    return "call"
end

-- Every optional access in a file as { line, column, endLine, endColumn, expr, kind, status, reason, guardLine }.
function Checker:check(file)
    self.source = self.project:source(file)
    self.accessesByKey = {}
    local found, seen = {}, {}
    local options = { capture = "arg", types = self.types, byName = true }
    for _, match in ipairs(self.project:query(file, accessQuery, options)) do
        local access, arg = match.access, match.arg
        local ok
        if match.pattern == 1 then
            ok = access:operator(self.source) == "*"
        elseif match.pattern == 2 then
            ok = access:operator(self.source) == "->"
        else
            ok = match.field:text(self.source) == "value" and match.args:namedChildCount() == 0
        end
        local id = arg:startByte() .. ":" .. access:startByte()
        if ok and match.type.pointers == 0 and not seen[id] then
            seen[id] = true
            local key = self:key(arg)
            found[#found + 1] = { access = access, arg = arg, kind = self:kindOf(arg), key = key }
            self.accessesByKey[key] = self.accessesByKey[key] or {}
            table.insert(self.accessesByKey[key], access)
        end
    end
    local results = {}
    for _, item in ipairs(found) do
        local fn = item.access
        while fn and fn:type() ~= "function_definition" and fn:type() ~= "translation_unit" do
            fn = fn:parent()
        end
        local unparsed = fn ~= nil and fn:type() == "function_definition" and fn:hasError()
        local reason, guardNode
        if not unparsed then
            reason, guardNode = self:findGuard(item.access, item.arg, item.kind)
        end
        local arg = item.arg:unparen()
        local point, finish = arg:startPoint(), arg:endPoint()
        results[#results + 1] = {
            line = point.row + 1,
            column = point.column + 1,
            endLine = finish.row + 1,
            endColumn = finish.column,
            expr = item.key,
            kind = item.kind,
            status = unparsed and "unparsed" or (reason and "checked" or "unchecked"),
            reason = reason,
            guardLine = guardNode and guardNode:startPoint().row + 1 or nil,
        }
    end
    table.sort(results, function(a, b)
        if a.line ~= b.line then return a.line < b.line end
        return a.column < b.column
    end)
    return results
end

-- For project:parallel: one checker per worker state, checking one file per call.
function M.worker(project, options)
    local checker = M.checker(project, options)
    return function(file) return checker:check(file) end
end

return M
