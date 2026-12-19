terraform {
  required_providers {
    vercel = { source = "vercel/vercel" }
  }
}

variable "project_id" { type = string }
variable "source_dir" { type = string }
variable "production" { type = bool }

data "vercel_project_directory" "app" {
  path = var.source_dir
}

resource "vercel_deployment" "this" {
  project_id  = var.project_id
  files       = data.vercel_project_directory.app.files
  path_prefix = data.vercel_project_directory.app.path
  production  = var.production
}

output "url" {
  value = "https://${vercel_deployment.this.url}"
}
