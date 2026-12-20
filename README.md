# SmartBin

Облачная система мониторинга умных урн: стенд на ESP32 (заполнение, пламя, бесконтактная крышка) и облачная часть на Vercel (приём телеметрии, пульт управления, CRM водителей, ИИ-помощник диспетчера на Gemini). Инфраструктура описана в Terraform.

Финальный проект по дисциплине «Основы облачных технологий», команда №2, группа IT1CCO-2501ИС.

- Приложение: https://smartbin-azure.vercel.app (панель диспетчера: https://smartbin-azure.vercel.app/cloud/)
- Релиз для проверки: тег `v1.0`

## Структура

| Папка | Что внутри |
|---|---|
| `firmware/smartbin_board/` | прошивка стенда (Arduino, ESP32). Секреты в `secrets.h`, шаблон `secrets.example.h` |
| `firmware/cloud_v2.md`, `cloud_v3.md` | код отправки телеметрии в облако и приёма команд |
| `vercel/` | сайт, панель `/cloud/`, функции `api/live.js`, `api/control.js`, `api/crm.js`, `api/ask.js` |
| `terraform/` | Terraform: модули `project`, `secrets`, `deployment`, окружения `envs/prod.tfvars`, `envs/dev.tfvars`, импорт существующего проекта |
| `tests/` | `api.test.mjs` (22 функциональных теста), `loadtest.mjs` (p50/p95), `eval/` (25 вопросов к ИИ-помощнику и результаты) |
| `docs/` | схема, плата, распиновка, BOM, вывод `terraform plan` |

## Развёртывание с нуля

```bash
export VERCEL_API_TOKEN=...          # Vercel → Account Settings → Tokens
export TF_VAR_device_key=...         # случайная строка, её же прописать в secrets.h платы
export TF_VAR_control_pin=...        # PIN пульта и руководителя CRM
export TF_VAR_gemini_api_key=...     # ключ Google AI Studio
cd terraform
terraform init
terraform workspace new prod
terraform plan  -var-file=envs/prod.tfvars
terraform apply -var-file=envs/prod.tfvars
```

`imports.tf` переводит под Terraform уже существующий проект `smartbin`. Для нового аккаунта удалите этот файл и укажите свою команду Vercel в `envs/prod.tfvars`.

State хранится локально (`terraform.tfstate.d/`) и в репозиторий не попадает (см. `.gitignore`).

## Тесты

```bash
cd vercel && npm install && cd ..
node --test tests/api.test.mjs
node tests/loadtest.mjs https://smartbin-azure.vercel.app/api/live 200 10
GEMINI_API_KEY=... node tests/eval/run_eval.mjs gemini-3.1-flash-lite
```
