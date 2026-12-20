-- Naming rule: functions that return bool should read like questions, such as isReady() or has_value().
local M = {}

M.prefixes = { "is", "has", "can", "should", "contains", "matches" }

-- A prefix must be a whole word: isReady and is_ready pass, island does not.
local function readsLikeQuestion(name, prefixes)
    if name:match("^operator") then return true end
    for _, prefix in ipairs(prefixes) do
        if name == prefix or name:match("^" .. prefix .. "[%u_]") then return true end
    end
    return false
end

-- Return { file, line, rule, message } findings for the functions and member functions in a context.
-- extra_prefixes adds accepted prefixes to M.prefixes.
function M.check(context, extraPrefixes)
    local prefixes = {}
    for _, prefix in ipairs(M.prefixes) do
        prefixes[#prefixes + 1] = prefix
    end
    for _, prefix in ipairs(extraPrefixes or {}) do
        prefixes[#prefixes + 1] = prefix
    end
    local findings = {}
    for _, kind in ipairs({ "functions", "memberFunctions" }) do
        for _, fn in ipairs(context[kind] or {}) do
            local name = (fn.name or ""):match("([^:]+)$") or ""
            if fn.returnType == "bool" and not readsLikeQuestion(name, prefixes) then
                local at = (fn.locations or {})[1] or fn.location or {}
                findings[#findings + 1] = {
                    file = at.file,
                    line = (at.start or {}).line or 0,
                    rule = "bool-name",
                    message = name .. " returns bool; name it like a question",
                }
            end
        end
    end
    return findings
end

return M
