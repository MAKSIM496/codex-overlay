BG, FG, DIM = "#2d2d2d", "#fafafa", "#c5c5c5"
NAMES = {"exec_command": "Команды терминала", "shared": "Совместные шаги",
         "write_stdin": "Ввод и ожидание", "exec": "Выполнение кода",
         "view_image": "Просмотр изображений", "web_search_call": "Веб-поиск",
         "apply_patch": "Правки файлов", "js": "JavaScript", "wait": "Ожидание"}


def number(n):
    return f"{n:,}".replace(",", " ")


def cache(data):
    n = data.get("input_tokens", 0)
    if not n or "cached_input_tokens" not in data:
        return "—"
    return f"{100 * data['cached_input_tokens'] / n:.1f}%".replace(".", ",")


def label(s, now):
    if not s or not s.total:
        return "Нет данных о токенах"
    age = max(0, int(now - s.stamp))
    timer = f"{age // 60}:{age % 60:02}" if age < 3600 else f"{age // 3600} ч"
    return f"Вызовы  {s.calls.total()}    ·    Токены  {number(s.total)}    ·    Кеш  {cache(s.last)}   {timer}"


def rows(s, limits):
    part, left = limits
    yield "Чат · оценка от лимита на 5 ч", "—" if part is None else f"≈ {part:g}%", True
    yield "Остаток по журналу", "—" if left is None else f"{left:g}%", False
    u = s.usage
    yield "Токены за весь чат", number(s.total), True
    yield "Вход без кеша", number(u.get("input_tokens", 0) - u.get("cached_input_tokens", 0)), False
    yield "Вход из кеша", number(u.get("cached_input_tokens", 0)), False
    yield "Ответы модели", number(u.get("output_tokens", 0)), False
    yield "Кеш за весь чат", cache(u), False
    yield "Кеш последнего шага", cache(s.last), False
    yield "Из кеша на этом шаге", number(s.last.get("cached_input_tokens", 0)), False
    yield "Токены за последний запрос", number(s.total - s.base), True
    yield "Вызовы за этот запрос", str(s.calls.total() - s.before), False
    yield "Вызовы за весь чат", str(s.calls.total()), True



