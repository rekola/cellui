#include <cellui/term/CellCharts.h>
#include "TestFramework.h"

#include <cellui/SurfacePlane.h>
#include <cellui/LineChart.h>
#include <cellui/Charts.h>

using namespace cellui;

TEST(linechart_redraws_only_when_the_curve_changes) {
  StyleProvider styles;
  CellBuffer b(4, 30);
  SurfacePlane root(b, styles);
  auto charts = cellui::term::cellCharts();
  LineChart meter(root, *charts);
  meter.resize(4, 30);
  std::vector<float> values(60, 0.4f);
  CHECK(meter.setValues(values));
  CHECK(!meter.setValues(values));
  values[20] = 0.9f;
  CHECK(meter.setValues(values));
  CHECK(!meter.setValues({}));
  root.refresh();
  CHECK(!b.toPlainText().empty());
  meter.clear();
  root.refresh();
  CHECK(b.toPlainText().empty());
}
