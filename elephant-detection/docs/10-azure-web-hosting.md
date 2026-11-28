
# Elephant Detection — Azure Cloud Implementation

Successfully access the HSLU Azure subscription.

| Configuration | Current status |
| --- | --- |
| Azure subscription | AIOT-Group3 |
| Subscription status | Active |
| Directory | HSLU lab directory |
| Subscription type | Enterprise Agreement |



## Cloud implementation roadmap

### Phase 1 — Hosting the dashboard

- Select the Azure hosting service

The dashboard is built using HTML, CSS and vanilla JavaScript. Using `Azure Static Web Apps — Free plan`.


### Create a resource group (if already done  skip step): ALl READY DONE (Read Only) 
A resource group is a logical container for related Azure resources. It will help us keep all the Elephant Detection cloud services organized.


A resource group is a logical container for related Azure resources. 

- It will help us keep all the Elephant Detection cloud services organized.

<img src='img/resource_groups.png' alt='Resource Group' width='500'>


Azure portal

Navigate to:

**AIOT-Group3 → Resource groups → Create**


Enter the following configuration:

| Field | Value |
| --- | --- |
| Subscription | AIOT-Group3 |
| Resource group | elephant-detection |
| Region | Switzerland North, if permitted |

The group already has a resource group dedicated to this project, reuse it rather than creating another one.

**Click Review + create, then Create.**

- The resource group itself does not incur a hosting charge.

### Verify the frontend repository

Before deploying, open VS Code on your laptop and navigate to your existing elephant-detection repository.

Open the terminal and run:

```bash 
pwd
```

Check the repository structure:

```bash 
ls -la
```

Locate the dashboard entry point:

```bash 
find . -name "index.html" -not -path "*/node_modules/*"
```

Check the Git repository:
```bash 
git remote -v
git branch --show-current
git status
```

We need to confirm the exact frontend directory because Azure must deploy the dashboard files, not the entire monorepo.

<img src='img/project_structure.png' alt='Project Structure' width='500'>


### Create Azure Static Web App

Return to the Azure portal

In the search bar at the top, search for **Static Web Apps**.

Select the service and click **Create**.

<img src='img/static_web.png' alt='Static Web' width='500'>


**Project details**

| Configuration | Value |
| --- | --- |
| Subscription | AIOT-Group3 |
| Resource group | elephant-detection |
| Name | elephant-detection-dashboard |
| Plan type | Free |
| Region | West Europe, if available and permitted |
| Deployment source | GitHub |

<img src='img/static_web.png' alt='Static Web' width='500'>


**Important**: Select Other as the deployment source because we are using GitLab. Microsoft provides this option for external source-control providers.

If a deployment authorization policy is requested, select **Deployment token**.

Click **Review + create**, confirm the Free plan, and click **Create**.

Once the deployment succeeds, click **Go to resource**.

<img src='img/static_web_implementation.png' alt='Static Web' width='500'>


### Obtain the deployment token
The deployment token authorizes GitLab to deploy your frontend files to Azure.

Inside your newly created Static Web App:
1. Open **Overview**.
2. Click **Manage deployment token**.
3. Copy the deployment token.
4. Keep it private.

Do not paste the token into the source code, commit it to GitLab or share it in screenshots.

## Connecting GitLab to Azure
### Verify your frontend directory
Before configuring GitLab, open your project in VS Code on your Mac.

- In the terminal, from your project root, run:
```bash 
pwd
ls -la
find . -name "index.html" -not -path "*/node_modules/*"
```

We will only deploy the `frontend directory` to Azure Static Web Apps.

The firmware, SQLite database, Python backend and gateway credentials must not be published as static website files.

### Configure GitLab CI/CD variables
Open your existing project in GitLab.

Navigate to:

**Settings → CI/CD → Variables → Expand → Add variable**

Configure the variable as follows:

<img src='img/ci_cd.png' alt='CI/CD' width='500'>

Click **Add variable**.


### Create the GitLab CI/CD pipeline

CI/CD stands for Continuous Integration and Continuous Delivery/Deployment. In our implementation, GitLab will automatically publish the dashboard whenever approved changes are pushed to the default branch.


<img src='img/ci_cd_pipeline.png' alt='CI/CD Pipeline' width='500'>


At the root of the repository, create/there is  a file called:

```shell
.gitlab-ci.yml
```

If this file already exists, integrate the following job into it rather than overwriting your team's existing pipeline.

```shell
stages:
  - deploy

deploy_dashboard:
  stage: deploy

  image: node:22-bookworm

  script:
    - echo "Checking deployment configuration..."

    - |
      if [ -z "$DEPLOYMENT_TOKEN" ]; then
        echo "ERROR: Deployment token is missing."
        exit 1
      fi

    - echo "Deployment token is available."

    - test -f elephant-detection/frontend/index.html

    - echo "Frontend index.html found."

    - npm install -g @azure/static-web-apps-cli@latest

    - export SWA_CLI_DEPLOYMENT_TOKEN="$DEPLOYMENT_TOKEN"

    - swa deploy ./elephant-detection/frontend --env production

  environment:
    name: production

  rules:
    - if: '$CI_COMMIT_BRANCH == $CI_DEFAULT_BRANCH'
```


This is adapted from Microsoft's official GitLab deployment approach for applications without a frontend framework.


**Understanding the configuration**

| Configuration | Purpose |
| --- | --- |
| `stages` | Defines pipeline stages |
| `deploy\_dashboard` | Names the deployment job |
| `image` | Provides the Azure deployment environment |
| `API\_TOKEN` | Authenticates the deployment |
| `APP\_PATH` | Locates your frontend files |
| `environment` | Identifies the production environment |
| `rules` | Restricts deployment to the default branch |


### Verify the pipeline
In GitLab, navigate to:

**Build → Pipelines**

You should eventually see something similar to this:

<img src='img/pipeline.png' alt='Verify Pipeline Working' width='500'>

GitLab CI/CD deployment pipeline has passed. 

<img src='img/deployment_validation.png' alt='Web Deployment Pipeline' width='500'>


### Verify the hosted dashboard

Now return to the Azure Portal.

1. Search for Static Web Apps.

2. Select elephant-detection-dashboard (or the name you assigned).

3. Navigate to Overview.

4. Locate the URL.

5. Click the URL to open your hosted dashboard.

The URL should have a format similar to:

```bash
https://<generated-name>.azurestaticapps.net
```

Actual url 
```bash 
https://wonderful-pond-06c5b7903.8.azurestaticapps.net
```