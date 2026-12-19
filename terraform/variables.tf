variable "vercel_team" {
  description = "Slug или id команды Vercel"
  type        = string
}

variable "project_name" {
  description = "Имя проекта Vercel (prod: smartbin, dev: smartbin-dev)"
  type        = string
}

variable "source_dir" {
  description = "Папка с сайтом и функциями /api"
  type        = string
  default     = "../vercel"
}

variable "production" {
  description = "Выкладывать как production-деплой"
  type        = bool
  default     = false
}

variable "device_key" {
  description = "Ключ платы ESP32 для POST /api/live (заголовок X-Device-Key)"
  type        = string
  sensitive   = true
}

variable "control_pin" {
  description = "PIN пульта и руководителя CRM (заголовок X-Control-Pin / X-Auth)"
  type        = string
  sensitive   = true
}

variable "gemini_api_key" {
  description = "Ключ Google Gemini для /api/ask (ИИ-помощник)"
  type        = string
  sensitive   = true
}
