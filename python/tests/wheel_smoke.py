"""Post-install smoke test run by cibuildwheel against the freshly built wheel (no display)."""

import prism


class M(prism.Model):
    x = prism.field(1)


m = M()
seen: list[int] = []
m.x.observe(seen.append)
with prism.headless(m, timeout=10.0) as app:
    m.x.value = 5
    app.wait_until(lambda: seen == [5])
templates = prism.project_template_dir()
for part in ("copier.yml", "templates/cpp_app", "templates/python_app"):
    assert (templates / part).exists(), f"wheel lacks project_templates/{part}"
print("wheel OK", seen)
