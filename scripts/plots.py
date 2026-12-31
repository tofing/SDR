"""Графики по записям I/Q и результатам программных проверок."""
from pathlib import Path
import argparse

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
BLUE, RED, TEAL, INK = "#2155A3", "#CE542F", "#008174", "#172D45"
plt.rcParams.update({
    "font.size": 11, "axes.spines.top": False, "axes.spines.right": False,
    "axes.edgecolor": "#BAC8D7", "text.color": INK, "axes.labelcolor": INK,
    "xtick.color": INK, "ytick.color": INK, "axes.titleweight": "bold",
    "axes.titlepad": 12, "axes.grid": True, "grid.color": "#E2E9F0",
    "axes.axisbelow": True, "legend.frameon": False,
})


def read_iq(file, dtype="<i2"):
    # В каждом отсчёте сначала идёт I, затем Q.
    if not file.stat().st_size or file.stat().st_size % (2 * np.dtype(dtype).itemsize):
        raise ValueError(f"{file}: неполная пара I/Q или пустой файл")
    data = np.fromfile(file, dtype=dtype)
    return data[::2] + 1j * data[1::2]


def save(fig, path):
    fig.savefig(path, dpi=155, bbox_inches="tight", pad_inches=0.15)
    plt.close(fig)


def waveform(ax, z, title):
    ax.plot(z.real, color=BLUE, lw=1.6, label="I")
    ax.plot(z.imag, color=RED, lw=1.4, label="Q")
    ax.set(title=title, xlabel="Номер отсчёта", ylabel="Амплитуда")
    ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.22), ncol=2)


def archives(dest):
    pair = read_iq(ROOT / "samples/pair.pcm")
    beacon = read_iq(ROOT / "samples/beacon.pcm")
    for x, name, title, size in [
        (pair, "pair", "Запись I/Q  ·  первые 100 отсчётов", 100),
        (beacon, "beacon", "Тон 200 кГц  ·  шесть периодов", 31),
    ]:
        fig, ax = plt.subplots(figsize=(9, 3.1), layout="constrained")
        waveform(ax, x[:size], title)
        save(fig, dest / (name + ".png"))


def qpsk(build, dest):
    points = read_iq(build / "constellation.cf32", "<f4") / (8 * 0.75)
    if points.size != 16:
        raise ValueError("Ожидается результат check_qpsk из 16 символов")
    fig, (a, b) = plt.subplots(1, 2, figsize=(9, 3.7), layout="constrained")
    waveform(a, points, "16 символов QPSK")
    a.set(xlabel="Номер символа", ylim=(-1.12, 1.12), xticks=range(0, 16, 3))
    b.set(xlabel="I", ylabel="Q", xlim=(-1.12, 1.12), ylim=(-1.12, 1.12),
          title="Код Грея", aspect="equal")
    b.scatter(points.real, points.imag, s=68, color=TEAL)
    for z in points[::4]:
        b.annotate(f"{int(z.imag < 0)}{int(z.real < 0)}", (z.real, z.imag),
                   xytext=(0, 10), textcoords="offset points", ha="center")
    save(fig, dest / "qpsk.png")


def receiver(build, dest):
    raw = read_iq(build / "rxdata.pcm")
    fixed = read_iq(build / "corrected.pcm")
    if len(raw) != len(fixed) or len(raw) < 12000:
        raise ValueError("Нужны парные записи receiver offline")
    smooth = np.convolve(fixed, np.ones(10) / 10)[:len(fixed)]
    frame = 1920 * 20
    fig, ax = plt.subplots(figsize=(9, 3.2), layout="constrained")
    for values, color, label in [(fixed, RED, "Вход"), (smooth, BLUE, "После фильтра")]:
        ax.plot(values[frame:frame+120].real, color=color, label=label, lw=1.65)
    ax.set(xlabel="Отсчёт внутри кадра", ylabel="I", title="Скользящее среднее по 10 отсчётам")
    ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.22), ncol=2)
    save(fig, dest / "filter.png")

    scores = [np.abs(smooth[10+k:12000:10]).mean() for k in range(10)]
    best = int(np.argmax(scores))
    fig, ax = plt.subplots(figsize=(9, 3.2), layout="constrained")
    bars = ax.bar(range(10), scores, color=[TEAL if k == best else BLUE for k in range(10)])
    ax.set(xticks=range(10), xlabel="Фаза стробирования", ylabel="Средний модуль",
           ylim=(0, 1.2*max(scores)), title="Выбор фазы на первых 12 000 отсчётах")
    ax.bar_label(bars, fmt="%.1f", padding=4)
    save(fig, dest / "phases.png")

    fig, axes = plt.subplots(1, 2, figsize=(9.2, 4.1), layout="constrained")
    for ax, data, title, col in zip(axes, [raw, fixed], ["До коррекции", "После коррекции"], [BLUE, TEAL]):
        # Активные символы 20 последовательных кадров после захвата.
        z = data[frame:frame+1920*20].reshape(20, 1920)[:, 11:1286:10].ravel()
        ax.scatter(z.real, z.imag, s=4, c=col, alpha=0.45, linewidths=0)
        ax.set(title=title, xlabel="I", ylabel="Q", xlim=(-530, 530),
               ylim=(-530, 530), aspect="equal")
    save(fig, dest / "cfo.png")


def symbol_phase(build, dest):
    values = np.loadtxt(build / "symbol_phase.csv", delimiter=",", skiprows=1)
    if values.shape != (96, 3) or not np.isfinite(values).all():
        raise ValueError("Нужна таблица фазы из команды receiver symbols")
    k, before, after = values.T
    fig, ax = plt.subplots(figsize=(9, 3.65), layout="constrained")
    ax.plot(k, before, color=BLUE, lw=2.3, label="До коррекции")
    ax.plot(k, after, color=TEAL, lw=2.3, label="После коррекции")
    ax.set(xlabel="Номер символа в сообщении", ylabel="Средний поворот фазы, °",
           title="Изменение фазы на протяжении 96 символов", ylim=(-9, 122),
           xlim=(0, 110), xticks=[0, 16, 32, 48, 64, 80, 95])
    for y, color, fmt in ((before[-1], BLUE, ".1f"), (after[-1], TEAL, ".3f")):
        ax.scatter([95], [y], color=color, s=24)
        text = format(y, fmt).replace(".", ",").replace("-", "−") + "°"
        ax.annotate(text, (95, y), xytext=(8, 1), textcoords="offset points",
                    color=color, va="center", weight="bold")
    ax.legend(loc="upper left")
    save(fig, dest / "symbol_phase.png")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--build", type=Path, default=ROOT / "build")
    cli.add_argument("--out", type=Path, default=ROOT / "images")
    args = cli.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    archives(args.out)
    qpsk(args.build, args.out)
    receiver(args.build, args.out)
    symbol_phase(args.build, args.out)
