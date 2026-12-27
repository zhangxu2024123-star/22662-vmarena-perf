$ErrorActionPreference='Continue'
Set-Location 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace'
$start = Get-Date -Format o
"start=$start" | Set-Content 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\trial_times.txt' -Encoding ASCII
& node 'D:\vueTemp\node\node_global\node_modules\@openai\codex\bin\codex.js' exec --skip-git-repo-check -s workspace-write -C 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\workspace' -c 'model_catalog_json="C:/Users/<user>/AppData/Local/Temp/codex_catalog_sanitized_22662.json"' --json -o 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\final_message.md' -- $([System.IO.File]::ReadAllText('C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\prompt.txt')) 1> 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\codex_events.jsonl' 2> 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\codex_stderr.log'
$code=$LASTEXITCODE
Add-Content 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\trial_times.txt' "end=$(Get-Date -Format o)"
Add-Content 'C:\Users\<user>\Documents\deepseek-harness\default-workspace\_b6_trial_codex_22662\trial_times.txt' "exit=$code"
exit $code

