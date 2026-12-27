FROM python:3.13-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    LANG=C.UTF-8 \
    POSTPROCESS_DATA=/data \
    POSTPROCESS_ROOTS=/media \
    TDARR_URL=http://tdarr:8265

# mkvmerge doet het echte werk; er is geen Python-tussenlaag (pymkv) nodig.
RUN apt-get update \
    && apt-get install -y --no-install-recommends mkvtoolnix \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt

COPY *.py ./
COPY templates ./templates
COPY static ./static

VOLUME /data
EXPOSE 8000
HEALTHCHECK --interval=60s --timeout=5s CMD python -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8000/healthz', timeout=4)"
# Precies 1 worker: de wachtrij en de voortgang leven in het geheugen van dit ene proces.
CMD ["gunicorn", "--bind", "0.0.0.0:8000", "--workers", "1", "--threads", "12", "--worker-class", "gthread", "--timeout", "120", "postprocess:create_app()"]
