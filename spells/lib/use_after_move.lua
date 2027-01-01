-- Policy for check-use-after-move: what moves a variable, what gives it a value again, and what uses it.
--
-- The flow engine answers reachability with `flow:reaching(node, classify)`: a move reaches a use when some
-- path from the move to the use passes no reinitialization. This file decides, for each statement, whether
-- the variable's last event there is a move (gen) or a reinitialization or declaration (kill), and orders
-- events inside the statement of the use itself. The rules follow clang-tidy's bugprone-use-after-move.
local M = {}

M.defaultMoveCalls = "std::move,std::forward"
-- clear and assign reinitialize standard containers and strings; reset and emplace smart pointers and optionals.
M.defaultReinitMethods = "clear,assign,reset,emplace"
-- A moved-from smart pointer is null, which is a valid state: only dereferencing it is a use.
M.defaultSmartPointers = "std::unique_ptr,std::shared_ptr,std::weak_ptr"
M.defaultExitCalls = "abort,terminate,exit,_Exit,quick_exit,std::abort,std::terminate,std::exit"
-- Library functions that give their arguments a value through a reference. Their declarations are not in
-- the scanned project, so `callTargets` cannot show the reference parameters.
M.defaultOutParameterCalls = "std::getline,getline,std::swap,swap,std::ranges::swap"
-- Assertions that end the path when their condition is the literal false, as in `ASSERT(false, "unreachable")`.
M.defaultAssertCalls = "assert,ASSERT,CHECK,REQUIRE,BOOST_ASSERT"

-- Operands that are never evaluated at run time: naming a variable there neither moves nor uses it.
local unevaluated = {
    sizeof_expression = true,
    alignof_expression = true,
    decltype = true,
    offsetof_expression = true,
    static_assert_declaration = true,
    requires_expression = true,
    requires_clause = true,
}

-- Whether `node` lies in an unevaluated operand inside `stop` (a statement or function).
local function inUnevaluated(node, stop)
    for ancestor in node:eachAncestor() do
        if unevaluated[ancestor:type()] then return true end
        if ancestor == stop then return false end
    end
    return false
end

local function list(text)
    local set = {}
    for item in text:gmatch("[^,%s]+") do
        set[item] = true
    end
    return set
end

-- `std::forward<T>` and `::std::move` name the same functions as `std::forward` and `std::move`.
local function calleeName(text) return (text:gsub("%s+", ""):gsub("<.*>$", ""):gsub("^::", "")) end

-- Whether a function-like macro's replacement never expands `parameter` as an expression of its own: every
-- occurrence is stringified (`#x`), pasted (`x ## y`), or a name after `::`, `.`, or `->`.
local function nameOnly(replacement, parameter)
    local start = 1
    while true do
        local first, last = replacement:find("%f[%w_]" .. parameter:gsub("%p", "%%%0") .. "%f[^%w_]", start)
        if not first then return true end
        local before = replacement:sub(1, first - 1):gsub("%s+$", "")
        local after = replacement:sub(last + 1):gsub("^%s+", "")
        local named = before:match("#$") or before:match("::$") or before:match("%.$") or before:match("%->$")
        if not named and not after:match("^##") then return false end
        start = last + 1
    end
end

local Checker = {}
Checker.__index = Checker

-- Options as the spell receives them; omitted ones take the defaults above.
function M.checker(project, options)
    local self = setmetatable({ project = project }, Checker)
    self.moveCalls = list(options.moveCalls or M.defaultMoveCalls)
    self.reinitMethods = list(options.reinitMethods or M.defaultReinitMethods)
    self.smartPointers = list(options.smartPointers or M.defaultSmartPointers)
    self.outParameters = options.outParameters ~= false
    self.outParameterCalls = list(options.outParameterCalls or M.defaultOutParameterCalls)
    -- clang-tidy does not follow exceptions into catch handlers; a move inside `try` whose consumer throws
    -- leaves the handler with a moved-from value, which `exceptionPaths` reports.
    self.paths = { exceptions = options.exceptionPaths == true }
    self.assertCalls = list(options.assertCalls or M.defaultAssertCalls)
    local asserts = {}
    for name in pairs(self.assertCalls) do
        asserts[#asserts + 1] = name
    end
    local exits = {}
    for name in pairs(list(options.exitCalls or M.defaultExitCalls)) do
        exits[#exits + 1] = name
    end
    project:replaceFlowPolicy(exits, asserts)
    return self
end

-- The variable an identifier names, as a key that tells apart every declared variable in the file.
function Checker:variableOf(identifier)
    local decl = self.project:declarationOf(identifier)
    if not decl or not decl.node then return nil end
    if decl.kind ~= "local" and decl.kind ~= "parameter" and decl.kind ~= "capture" then return nil end
    return decl.node:id() .. ":" .. decl.name, decl
end

function Checker:isSmartPointer(identifier, decl)
    local type = self.project:typeOf(identifier) or decl.type
    if not type then return false end
    local name = type.name and type.name:gsub("^::", "") or ""
    return self.smartPointers[name] == true
end

-- For each function-like macro in the project, the argument positions it never expands as an expression.
-- A name passed there, as `meta` in `JS(meta)` with `#define JS(x) jss::x`, refers to no variable. A macro
-- defined more than once counts a position only when every definition agrees.
function Checker:macroNamePositions()
    if self.macroPositions then return self.macroPositions end
    local context = self.project:context({
        categories = { "macros" },
        fields = { macros = { "name", "parameters", "replacement", "isFunctionLike" } },
    })
    local positions = {}
    for _, macro in ipairs(context.macros or {}) do
        if macro.isFunctionLike then
            local these = {}
            for index, parameter in ipairs(macro.parameters or {}) do
                if parameter ~= "..." and nameOnly(macro.replacement or "", parameter) then these[index] = true end
            end
            local known = positions[macro.name]
            if known then
                for index in pairs(known) do
                    if not these[index] then known[index] = nil end
                end
            else
                positions[macro.name] = these
            end
        end
    end
    self.macroPositions = positions
    return positions
end

-- Whether `node` is in the arguments of an assertion whose condition is the literal false, such as the
-- message arguments of `ASSERT(false, "unexpected {}", name)`. Its author declares that path impossible.
function Checker:inFailingAssertion(node, stop)
    for ancestor in node:eachAncestor() do
        if ancestor:type() == "call_expression" then
            local callee = ancestor:childByFieldName("function")
            local args = ancestor:childByFieldName("arguments")
            local condition = args and args:namedChild(0)
            if
                callee
                and condition
                and self.assertCalls[calleeName(callee:text(self.source))]
                and (condition:unparen():text(self.source) == "false" or condition:unparen():text(self.source) == "0")
            then
                return true
            end
        end
        if ancestor == stop then return false end
    end
    return false
end

-- The 1-based position of `node` among the named children of `args`, or nil.
local function argumentIndex(args, node)
    local index = 0
    for child in args:eachNamedChild() do
        index = index + 1
        if child == node then return index end
    end
    return nil
end

-- Whether passing `identifier` to `call` binds it to a non-const lvalue reference: an out-parameter.
-- The lambda a call invokes: the callee itself, or a local variable initialized with a lambda.
function Checker:calledLambda(callee)
    local node = callee:unparen()
    if node:type() == "lambda_expression" then return node end
    if node:type() ~= "identifier" then return nil end
    local decl = self.project:declarationOf(node)
    local initializer = decl and decl.initializer and decl.initializer:unparen()
    if initializer and initializer:type() == "lambda_expression" then return initializer end
    return nil
end

-- The spelling of each parameter's type in a lambda, without the parameter's name.
function Checker:lambdaParameterTypes(lambda)
    local declarator = lambda:childByFieldName("declarator")
    local parameters = declarator and declarator:childByFieldName("parameters")
    local types = {}
    if not parameters then return types end
    for parameter in parameters:eachNamedChild() do
        local inner = parameter:childByFieldName("declarator")
        local name = inner and inner:declaredIdentifier()
        if name then
            types[#types + 1] = self.source:sub(parameter:startByte() + 1, name:startByte())
                .. self.source:sub(name:endByte() + 1, parameter:endByte())
        else
            types[#types + 1] = parameter:text(self.source)
        end
    end
    return types
end

local function nonConstLvalueReference(text)
    local parsed = text and vibe.cpp.parseType(text)
    return parsed ~= nil and parsed.reference == "&" and not parsed.isConst
end

function Checker:passedAsOutParameter(identifier, call, args)
    local index = argumentIndex(args, identifier)
    if not index then return false end
    -- A lambda's parameters are in the source; `callTargets` only knows the project's functions.
    local lambda = self:calledLambda(call:childByFieldName("function"))
    if lambda then return nonConstLvalueReference(self:lambdaParameterTypes(lambda)[index]) end
    local targets = self.project:callTargets(call)
    if not targets or #targets.candidates == 0 then return false end
    for _, candidate in ipairs(targets.candidates) do
        if not nonConstLvalueReference(candidate.parameterTypes and candidate.parameterTypes[index]) then
            return false
        end
    end
    return true
end

-- What an occurrence of the variable does: "reinit" with the byte where it takes effect, "use", "deref",
-- or nothing for a declarator, an unevaluated operand, or a capture by reference.
function Checker:occurrence(identifier, element)
    if inUnevaluated(identifier, element) then return nil end
    if self:inFailingAssertion(identifier, element) then return nil end
    local parent = identifier:parent()
    local ptype = parent and parent:type()
    if ptype == "assignment_expression" and parent:childByFieldName("left") == identifier then
        if parent:operator(self.source) == "=" then return "reinit", parent:endByte(), parent end
        return "use"
    end
    if ptype == "field_expression" and parent:childByFieldName("argument") == identifier then
        local call = parent:parent()
        local field = parent:childByFieldName("field")
        if
            parent:operator(self.source) == "."
            and call
            and call:type() == "call_expression"
            and call:childByFieldName("function") == parent
            and field
            and self.reinitMethods[field:text(self.source)]
        then
            return "reinit", call:endByte(), call
        end
        return parent:operator(self.source) == "->" and "deref" or "use"
    end
    -- `stream >> s` reads into `s` through a reference, like std::getline.
    if ptype == "binary_expression" and parent:childByFieldName("right") == identifier then
        if parent:operator(self.source) == ">>" then return "reinit", parent:endByte(), parent end
    end
    if ptype == "pointer_expression" and parent:operator(self.source) == "*" then return "deref" end
    if ptype == "subscript_expression" and parent:childByFieldName("argument") == identifier then return "deref" end
    if ptype == "argument_list" then
        local call = parent:parent()
        local callee = call and call:type() == "call_expression" and call:childByFieldName("function")
        if callee and callee:type() == "identifier" then
            local named = self:macroNamePositions()[callee:text(self.source)]
            if named and named[argumentIndex(parent, identifier)] then return nil end
        end
    end
    if ptype == "argument_list" and self.outParameters then
        local call = parent:parent()
        if call and call:type() == "call_expression" then
            local callee = call:childByFieldName("function")
            if callee and self.outParameterCalls[calleeName(callee:text(self.source))] then
                return "reinit", call:endByte(), call
            end
            if self:passedAsOutParameter(identifier, call, parent) then return "reinit", call:endByte(), call end
        end
    end
    if ptype == "lambda_capture_specifier" then
        local before = identifier:prevSibling()
        if before and before:text(self.source) == "&" then return nil end
    end
    return "use"
end

-- Every move call in the file whose single argument names a local, parameter, or capture.
function Checker:moves(root)
    local found = {}
    local pattern = "(call_expression function: (_) @callee arguments: (argument_list . (identifier) @arg .)) @call"
    for _, match in ipairs(root:query(pattern):value()) do
        if self.moveCalls[calleeName(match.callee:text(self.source))] and not inUnevaluated(match.call, root) then
            local key, decl = self:variableOf(match.arg)
            if key then found[#found + 1] = { call = match.call, arg = match.arg, key = key, decl = decl } end
        end
    end
    return found
end

-- The variable's events in one function: moves, reinitializations, and uses, each with its statement.
function Checker:events(flow, functionNode, variable)
    local events = {}
    local name = variable.decl.name
    local smart = self:isSmartPointer(variable.arg, variable.decl)
    for _, match in ipairs(functionNode:query("(identifier) @id"):value()) do
        local id = match.id
        if id:text(self.source) == name and self:variableOf(id) == variable.key then
            local owner = self.project:flowOf(id)
            local element = owner and owner:functionNode() == functionNode and flow:elementOf(id)
            if element then
                local move = variable.movesByArg[id:id()]
                if move then
                    events[#events + 1] = {
                        kind = "move",
                        at = move.call:endByte(),
                        node = id,
                        effect = move.call,
                        call = move.call,
                        element = element,
                    }
                end
                local kind, at, effect = self:occurrence(id, element)
                if kind == "reinit" then
                    events[#events + 1] = { kind = "reinit", at = at, node = id, effect = effect, element = element }
                elseif kind == "deref" or (kind == "use" and not smart) then
                    events[#events + 1] =
                        { kind = "use", at = id:startByte(), node = id, effect = id, element = element }
                end
            end
        end
    end
    return events
end

-- The use's report, or nil when no move reaches it.
function Checker:judge(flow, variable, use, byElement)
    -- Inside the use's statement, consider events that can run before it. A reinitialization makes the value
    -- fresh, and an earlier use has already been reported. Flow decides expression ordering and exclusivity.
    local candidates, effects = {}, {}
    for _, event in ipairs(byElement[use.element:id()] or {}) do
        if event ~= use then
            candidates[#candidates + 1] = event
            effects[#effects + 1] = event.effect
        end
    end
    local latest = flow:latestBefore(use.effect, effects)
    for _, index in ipairs(latest) do
        local event = candidates[index]
        if event.kind == "move" then
            local unsequenced = flow:order(event.effect, use.effect) == "unordered"
            return event.call, unsequenced and "unsequenced with the move" or "later in the same statement"
        end
    end
    if #latest > 0 then return nil end

    -- Otherwise a move in another statement must reach the use's statement on some path. A statement whose
    -- last event is a reinitialization ends the path, and so does one whose last event is a use: that use
    -- is the first after the move on this path and is reported instead, so each move is reported once.
    local function classify(node, _, value)
        if value ~= nil then return nil end
        if node == variable.decl.node then return "kill", "declared" end
        local events = byElement[node:id()] or {}
        local effects = {}
        for _, event in ipairs(events) do
            effects[#effects + 1] = event.effect
        end
        local latestEvents = flow:latest(effects)
        for _, index in ipairs(latestEvents) do
            local event = events[index]
            if event.kind == "move" then return "gen", tostring(event.call:id()) end
        end
        if #latestEvents > 0 then return "kill", events[latestEvents[1]].kind end
        return nil
    end
    local answer = flow:reaching(use.node, classify, self.paths)
    if answer.unreachable or #answer.gens == 0 then return nil end
    local nearest
    for _, gen in ipairs(answer.gens) do
        for _, event in ipairs(byElement[gen.node:id()] or {}) do
            if event.kind == "move" and tostring(event.call:id()) == gen.reason then
                if not nearest or event.at > nearest.at then nearest = event end
            end
        end
    end
    if not nearest then return nil end
    if nearest.at > use.at then return nearest.call, "in an earlier loop iteration" end
    return nearest.call, nil
end

-- Every use after a move in a file as { line, column, endLine, endColumn, name, status, moveLine, moveColumn, reason }.
function Checker:check(file)
    self.source = self.project:source(file)
    local root = self.project:tree(file):rootNode()
    local groups, order = {}, {}
    for _, move in ipairs(self:moves(root)) do
        local flow = self.project:flowOf(move.call)
        local functionNode = flow and flow:functionNode()
        if functionNode and not functionNode:hasError() then
            local groupKey = functionNode:id() .. "/" .. move.key
            local group = groups[groupKey]
            if not group then
                group = {
                    flow = flow,
                    functionNode = functionNode,
                    key = move.key,
                    decl = move.decl,
                    arg = move.arg,
                    movesByArg = {},
                }
                groups[groupKey], order[#order + 1] = group, groupKey
            end
            group.movesByArg[move.arg:id()] = move
        end
    end

    local results = {}
    for _, groupKey in ipairs(order) do
        local group = groups[groupKey]
        local events = self:events(group.flow, group.functionNode, group)
        local byElement = {}
        for _, event in ipairs(events) do
            local id = event.element:id()
            byElement[id] = byElement[id] or {}
            table.insert(byElement[id], event)
        end
        for _, event in ipairs(events) do
            if event.kind == "use" then
                local move, reason = self:judge(group.flow, group, event, byElement)
                if move then
                    local point, finish = event.node:startPoint(), event.node:endPoint()
                    local moved = move:startPoint()
                    results[#results + 1] = {
                        line = point.row + 1,
                        column = point.column + 1,
                        endLine = finish.row + 1,
                        endColumn = finish.column,
                        name = group.decl.name,
                        status = "moved",
                        moveLine = moved.row + 1,
                        moveColumn = moved.column + 1,
                        reason = reason,
                    }
                end
            end
        end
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
