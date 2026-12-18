FROM python:3.13-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    CANDLEVIEW_DB=/data/candleview.db

WORKDIR /app
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

COPY candleview.py ./
COPY templates ./templates
COPY static ./static

RUN useradd --system --uid 10001 --no-create-home candleview \
    && mkdir /data && chown candleview:candleview /data
USER candleview

VOLUME /data
EXPOSE 8000
HEALTHCHECK --interval=60s --timeout=5s CMD python -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8000/healthz', timeout=4)"
CMD ["gunicorn", "--bind", "0.0.0.0:8000", "--workers", "2", "--threads", "8", "--worker-class", "gthread", "--preload", "--no-control-socket", "--access-logfile", "-", "candleview:app"]
