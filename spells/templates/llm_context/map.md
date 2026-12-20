# Codebase map

## Source directories

{% for directory in directories %}- `{{ directory.path }}`: {{ directory.count }} file{% if directory.count != 1 %}s{% endif %}
{% endfor %}

## Major namespaces

{% for namespace in namespaces %}- [{{ namespace.name }}]({{ namespace.shard }}){% if namespace.brief != "" %}: {{ namespace.brief }}{% endif %}
{% endfor %}
