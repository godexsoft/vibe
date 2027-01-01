-- project:parallel runs a module's worker on each item on worker threads and returns plain results in item order.
local module = "tests/lib/parallel_worker.lua"
local fixtures = vibe.files.find({ "tests/fixtures/optional_access" }, { ".*\\.cpp$" }):value()
table.sort(fixtures)
assert(#fixtures > 1, "no optional-access fixtures found")
local project = vibe.project(fixtures, { documentation = false, trees = true }):value()

local results = project:parallel({ module = module, items = fixtures })
assert(#results == #fixtures)
for index, file in ipairs(fixtures) do
    local result = results[index]
    assert(result.file == file and result.size == #project:source(file))
    assert(math.type(result.values[1]) == "integer" and result.values[1] == 1)
    assert(result.values[2] == 2.5 and result.values[3] == true and result.values[4] == "text")
end

assert(next(project:parallel({ module = module, items = fixtures, options = { mode = "nil" } })) == nil)
assert(next(project:parallel({ module = module, items = {} })) == nil)

-- A worker that starts another parallel run gets its results; core runs the nested tasks on that worker.
local nested = project:parallel({ module = module, items = fixtures, options = { mode = "nested", module = module } })
for index, file in ipairs(fixtures) do
    assert(nested[index][1].file == file)
end

-- The same analysis gives the same answers on worker threads as on the calling one.
local function same(left, right)
    if type(left) ~= "table" or type(right) ~= "table" then return left == right end
    for key, value in pairs(left) do
        if not same(value, right[key]) then return false end
    end
    for key in pairs(right) do
        if left[key] == nil then return false end
    end
    return true
end
local parallel = project:parallel({ module = "spells/lib/optional_access.lua", items = fixtures, options = {} })
local checker = dofile("spells/lib/optional_access.lua").checker(project, {})
for index, file in ipairs(fixtures) do
    assert(same(parallel[index], checker:check(file)), "parallel and serial results differ for " .. file)
end

-- The call graph of html-doc resolves calls on worker threads.
local graphModule = "spells/lib/call_graph.lua"
local graphs = project:parallel({ module = graphModule, items = fixtures })
local callGraph = dofile(graphModule)
local graphOf = callGraph.worker(project)
local resolvedCalls = 0
for index, file in ipairs(fixtures) do
    assert(same(graphs[index], graphOf(file)), "parallel and serial call graphs differ for " .. file)
    assert(#graphs[index].starts == #callGraph.calls(project, file))
    for _ in pairs(graphs[index].resolved) do
        resolvedCalls = resolvedCalls + 1
    end
end
assert(resolvedCalls > 0, "no call in the fixtures has a single target")

local ranges = {
    { first = 0, last = 100, furthest = 100, item = "outer" },
    { first = 10, last = 20, furthest = 100, item = "inner" },
}
assert(callGraph.callerAt(ranges, 5) == "outer" and callGraph.callerAt(ranges, 15) == "inner")
assert(callGraph.callerAt(ranges, 20) == "outer" and callGraph.callerAt(ranges, 100) == nil)

local function failure(spec)
    local ok, message = pcall(project.parallel, project, spec)
    assert(not ok, "expected project:parallel to fail")
    return tostring(message)
end
local function contains(text, part) return text:find(part, 1, true) ~= nil end

local failed = failure({ module = module, items = fixtures, options = { mode = "fail", failOn = fixtures[2] } })
assert(contains(failed, fixtures[2]) and contains(failed, "boom"), failed)
assert(contains(failure({ module = module, items = fixtures, options = { mode = "userdata" } }), "not a userdata"))
local policy = failure({ module = module, items = { fixtures[1] }, options = { mode = "policy" } })
assert(contains(policy, "cannot change"), policy)
assert(
    contains(failure({ module = "tests/lib/fixture_expectations.lua", items = fixtures }), "worker(project, options)")
)
assert(contains(failure({ items = fixtures }), "module path"))

print("parallel OK")
return true
