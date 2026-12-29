FROM python:3.13-slim

ENV PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1 \
    LANG=C.UTF-8 \
    OVTEST_DATA=/data \
    OVGAME=/ovgame

WORKDIR /app
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt \
    # rasters voor RD en NAP: nodig om 3DBAG (geocentrisch) op de kaart te leggen
    && python -c "import pyproj,urllib.request as u; [open(pyproj.datadir.get_data_dir()+'/'+f,'wb').write(u.urlopen('https://cdn.proj.org/'+f).read()) for f in ('nl_nsgi_rdtrans2018.tif','nl_nsgi_nlgeo2018.tif')]" \
    && python -c "from pyproj import Transformer as T; h=T.from_crs('EPSG:4937','EPSG:7415',always_xy=True).transform(5.48,51.44,60)[2]; assert 10<h<20,h"

COPY *.py routes_brabant.txt ./
COPY static ./static

VOLUME /data
EXPOSE 8000
HEALTHCHECK --interval=60s --timeout=5s --start-period=60s CMD python -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8000/healthz', timeout=4)"
# 1 worker: vergrendeling van de cache leeft in dit ene proces.
CMD ["gunicorn", "--bind", "0.0.0.0:8000", "--workers", "1", "--threads", "40", "--worker-class", "gthread", "--timeout", "120", "app:create_app()"]
