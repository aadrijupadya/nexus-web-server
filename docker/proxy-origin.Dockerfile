FROM python:3.12-slim
WORKDIR /app
COPY proxy_origin.py .
USER nobody
EXPOSE 8081
CMD ["python3", "-u", "proxy_origin.py"]
