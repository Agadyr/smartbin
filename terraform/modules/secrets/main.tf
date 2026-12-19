terraform {
  required_providers {
    vercel = { source = "vercel/vercel" }
  }
}

variable "project_id" { type = string }
variable "secrets" {
  type      = map(string)
  sensitive = true
}

# Секреты попадают только в переменные окружения Vercel (тип sensitive, только production).
resource "vercel_project_environment_variable" "this" {
  for_each   = nonsensitive(toset(keys(var.secrets)))
  project_id = var.project_id
  key        = each.key
  value      = var.secrets[each.key]
  target     = ["production"]
  sensitive  = true
}

output "keys" {
  value = [for k in keys(vercel_project_environment_variable.this) : k]
}
