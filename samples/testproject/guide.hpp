/** @page sample_guide Sample project guide
 *
 * This authored page demonstrates headings, sections, links, images, and
 * snippets. Begin with @ref sample::Counter and then try @ref sample::apply.
 *
 * @section sample_setup Set up a counter
 *
 * Construct a counter with a positive limit. The implementation is shown here:
 *
 * @snippet src/sample.cpp [sample-apply]
 *
 * The entire implementation is available with source line numbers:
 * @include{lineno} src/sample.cpp
 *
 * @section sample_flow Explore a workflow
 *
 * The @ref sample::flow::Step hierarchy has an abstract adjustment branch
 * and a reset branch. @ref sample::flow::Plan has fixed and dynamic strategies.
 * Open the call graph on @ref sample::flow::runDemonstration to follow the
 * operations from a plan into the counter API.
 *
 * @section sample_navigation Where to go next
 *
 * @subpage sample_api_notes
 *
 * Read the @ref sample_api_notes page for details, or jump to
 * @ref sample::Counter::add. The image below illustrates the value flow.
 * @anchor sample-flow
 *
 * @image html assets/flow.svg "Counter value flow" width=420px
 */

/** @page sample_api_notes API notes
 *
 * @section sample_results Results
 *
 * @ref sample::Result carries the outcome and the current value. The
 * @ref sample::Status values distinguish success from two kinds of rejection.
 */
