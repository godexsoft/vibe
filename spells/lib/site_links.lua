-- URL registry for one generated HTML site. Entity tables are identity keys, so
-- overloads with the same written name retain distinct destinations.
local M = {}

-- Create an empty registry.
function M.new()
    local entityUrls, fragments, locations = {}, {}, {}
    local registry = { fragments = fragments, locations = locations }

    -- Assign item its page URL; registering a different URL for the same item is an error.
    function registry:register(item, url)
        assert(item and url, "Site link requires an entity and URL")
        local previous = entityUrls[item]
        assert(not previous or previous == url, "Entity has conflicting site URLs")
        entityUrls[item] = url
        return url
    end

    function registry:url(item) return entityUrls[item] end

    -- Map an anchor id, such as a heading, to the page that holds it.
    function registry:fragment(id, url) fragments[id] = url end

    -- Map a source-page line link to the first documentation URL declared there.
    function registry:location(sourceUrl, url)
        if sourceUrl and not locations[sourceUrl] then locations[sourceUrl] = url end
    end

    function registry:fragment_url(id) return fragments[id] end

    function registry:location_url(sourceUrl) return locations[sourceUrl] end

    return registry
end

return M
