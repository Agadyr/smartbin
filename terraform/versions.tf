terraform {
  required_version = ">= 1.6"
  required_providers {
    vercel = {
      source  = "vercel/vercel"
      version = "~> 3.0"
    }
  }
  # State хранится локально у тимлида: terraform.tfstate.d/<workspace>/terraform.tfstate.
  # Файл в .gitignore и в репозиторий не попадает.
  backend "local" {}
}

provider "vercel" {
  # Токен берётся из переменной окружения VERCEL_API_TOKEN, в коде его нет.
  team = var.vercel_team
}
