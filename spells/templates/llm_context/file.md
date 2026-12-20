# {{ path }}{% if parts > 1 %} (part {{ part }}/{{ parts }}){% endif %}

{% for entity in entities %}

## {{ entity.kind }} {{ entity.name }} @L{{ entity.line }}

{{ entity.signature }}
{% if length(entity.otherLocations) > 0 %}also: {% for at in entity.otherLocations %}{{ at }}{% if not loop.is_last %}, {% endif %}{% endfor %}
{% endif %}
{% if entity.access != "" %}access: {{ entity.access }}
{% endif %}{% if length(entity.extras) > 0 %}meta: {% for extra in entity.extras %}{{ extra }}{% if not loop.is_last %}; {% endif %}{% endfor %}
{% endif %}{% if entity.brief != "" %}{{ entity.brief }}
{% endif %}{% if entity.description != "" %}{{ entity.description }}
{% endif %}{% for param in entity.tparams %}- tparam {{ param.name }}: {{ param.text }}
{% endfor %}{% for param in entity.params %}- param {{ param.name }}: {{ param.text }}
{% endfor %}{% for tag in entity.tags %}- {{ tag.name }}{% if tag.text != "" %}: {{ tag.text }}{% endif %}
{% endfor %}
{% endfor %}
