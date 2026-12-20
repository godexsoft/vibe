/**
 * @brief A small API for the HTML route test.
 */
struct Base {};

/**
 * @brief A derived record for inheritance graph links.
 */
struct Api : public virtual Base {};

/**
 * @brief A record with a field and parameter naming another record.
 */
struct Holder {
    /**
     * @brief An API instance held by this record.
     */
    Api value;

    /**
     * @brief Accept an API value.
     */
    void
    accept(Api const& input);
};

/**
 * @brief A destination for call graph fixture calls.
 */
inline void
graphTarget()
{
}

/**
 * @brief A constructor with a visible caller and callee.
 */
struct Maker {
    /**
     * @brief Run the graph target while constructing.
     */
    Maker()
    {
        graphTarget();
    }
};

/**
 * @brief Calls a target from several control-flow contexts.
 * @callgraph
 */
inline void
graphCaller(bool enabled)
{
    Maker made{};
    graphTarget();
    if (enabled)
        graphTarget();
    for (int index = 0; index < 2; ++index)
        graphTarget();
}

TEST(RouteGraph, FirstCaller)
{
    graphTarget();
}

TEST(RouteGraph, SecondCaller)
{
    graphTarget();
}
