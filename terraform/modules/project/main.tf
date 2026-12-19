terraform {
  required_providers {
    vercel = { source = "vercel/vercel" }
  }
}

variable "name" { type = string }

# Регион функций не задаётся: используется регион по умолчанию проекта (iad1).
resource "vercel_project" "this" {
  name      = var.name
  framework = null
}

output "project_id" {
  value = vercel_project.this.id
}
