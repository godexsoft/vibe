-- Find concurrency that bypasses stdexec: thread headers, std threading facilities, POSIX and C11 thread calls,
-- and extra stdexec execution contexts, which start their own threads outside the shared one.
local M = {}

M.rule = "raw-concurrency"

M.headers = {
    ["thread"] = true,
    ["future"] = true,
    ["pthread.h"] = true,
    ["threads.h"] = true,
}

-- Names directly inside a namespace; `std::thread::hardware_concurrency` matches `std::thread`.
M.names = {
    std = {
        thread = true,
        jthread = true,
        this_thread = true,
        async = true,
        launch = true,
        future = true,
        shared_future = true,
        promise = true,
        packaged_task = true,
    },
    exec = {
        static_thread_pool = true,
        single_thread_context = true,
        timed_thread_context = true,
    },
}

M.prefixes = { "pthread_", "thrd_" }

local function nameText(node, source)
    local kind = node:type()
    if kind == "template_type" or kind == "template_function" then return node:childByFieldName("name"):text(source) end
    return node:text(source)
end

-- The components of a qualified name without template arguments, as { "std", "thread", "id" }.
local function components(node, source, list)
    local scope = node:childByFieldName("scope")
    if scope then list[#list + 1] = nameText(scope, source) end
    local name = node:childByFieldName("name")
    if name and name:type() == "qualified_identifier" then
        components(name, source, list)
    elseif name then
        list[#list + 1] = nameText(name, source)
    end
    return list
end

local function finding(node, message)
    local start, finish = node:startPoint(), node:endPoint()
    return {
        line = start.row + 1,
        column = start.column + 1,
        endLine = finish.row + 1,
        endColumn = finish.column + 1,
        rule = M.rule,
        message = message,
    }
end

local function matches(root, pattern) return root:query(pattern):value() end

-- Return { line, column, rule, message } findings for one parsed file.
function M.check(source, root)
    local findings = {}

    for _, match in ipairs(matches(root, "(preproc_include path: (_) @path)")) do
        local header = match.path:text(source):sub(2, -2)
        if M.headers[header] then
            findings[#findings + 1] =
                finding(match.path, ("<%s> starts raw threads; run concurrent work through stdexec"):format(header))
        end
    end

    -- Only the outermost name of a chain such as `std::thread::id` reports, once.
    for _, match in ipairs(matches(root, "(qualified_identifier) @name")) do
        local parent = match.name:parent()
        if not (parent and parent:type() == "qualified_identifier") then
            local parts = components(match.name, source, {})
            local namespace = M.names[parts[1]]
            if namespace and parts[2] and namespace[parts[2]] then
                local name = parts[1] .. "::" .. parts[2]
                findings[#findings + 1] =
                    finding(match.name, ("%s runs work outside the shared stdexec context"):format(name))
            end
        end
    end

    for _, match in ipairs(matches(root, "[(identifier) (type_identifier)] @name")) do
        local text = match.name:text(source)
        for _, prefix in ipairs(M.prefixes) do
            if text:sub(1, #prefix) == prefix then
                findings[#findings + 1] =
                    finding(match.name, ("%s starts raw threads; run concurrent work through stdexec"):format(text))
                break
            end
        end
    end

    table.sort(findings, function(a, b)
        if a.line ~= b.line then return a.line < b.line end
        return a.column < b.column
    end)
    return findings
end

return M
