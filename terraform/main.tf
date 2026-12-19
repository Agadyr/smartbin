module "project" {
  source = "./modules/project"
  name   = var.project_name
}

module "secrets" {
  source     = "./modules/secrets"
  project_id = module.project.project_id
  secrets = {
    DEVICE_KEY     = var.device_key
    CONTROL_PIN    = var.control_pin
    GEMINI_API_KEY = var.gemini_api_key
  }
}

module "deployment" {
  source     = "./modules/deployment"
  project_id = module.project.project_id
  source_dir = var.source_dir
  production = var.production
  depends_on = [module.secrets]
}
