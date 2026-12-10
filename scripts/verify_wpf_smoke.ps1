param([Parameter(Mandatory = $true)][string]$Exe)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$process = Start-Process -FilePath $Exe -PassThru
try {
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    $window = $null
    while ([DateTime]::UtcNow -lt $deadline) {
        $process.Refresh()
        if ($process.HasExited) { throw "WPF exited before opening a window: $($process.ExitCode)" }
        $condition = [System.Windows.Automation.PropertyCondition]::new(
            [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $process.Id)
        $window = [System.Windows.Automation.AutomationElement]::RootElement.FindFirst(
            [System.Windows.Automation.TreeScope]::Children, $condition)
        if ($null -ne $window) { break }
        Start-Sleep -Milliseconds 200
    }
    if ($null -eq $window) { throw 'WPF window not found within 20s' }
    Start-Sleep -Seconds 2
    function Find-Button([string]$id) {
        $condition = [System.Windows.Automation.AndCondition]::new(
            [System.Windows.Automation.PropertyCondition]::new(
                [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
                [System.Windows.Automation.ControlType]::Button),
            [System.Windows.Automation.PropertyCondition]::new(
                [System.Windows.Automation.AutomationElement]::AutomationIdProperty, $id))
        return $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $condition)
    }
    function Wait-Enabled([string]$id) {
        $deadline = [DateTime]::UtcNow.AddSeconds(10)
        do {
            $element = Find-Button $id
            if ($null -ne $element -and $element.Current.IsEnabled) { return $element }
            Start-Sleep -Milliseconds 200
        } while ([DateTime]::UtcNow -lt $deadline)
        throw "Button $id was not enabled within 10s"
    }
    function Invoke-Button([string]$id) {
        $element = Wait-Enabled $id
        Write-Output "Invoking $id"
        $element.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
        Start-Sleep -Seconds 2
    }
    Invoke-Button 'MockStartButton'
    $textCondition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::Text)
    $texts = $window.FindAll([System.Windows.Automation.TreeScope]::Descendants, $textCondition)
    $online = $false
    foreach ($text in $texts) {
        if ($text.Current.Name -match 'ONLINE') { $online = $true }
        Write-Output $text.Current.Name
    }
    if (-not $online) { throw 'Mock ONLINE state was not displayed' }
    Invoke-Button 'StopButton'
    Invoke-Button 'OneShotButton'
    $texts = $window.FindAll([System.Windows.Automation.TreeScope]::Descendants, $textCondition)
    $oneShot = $false
    foreach ($text in $texts) { if ($text.Current.Name -match 'ONESHOT') { $oneShot = $true } }
    if (-not $oneShot) { throw 'Mock ONESHOT state was not displayed' }
    Invoke-Button 'StopButton'
    Invoke-Button 'PreviewButton'
    $previewCondition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::AutomationIdProperty, 'PreviewStatus')
    $previewText = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $previewCondition)
    if ($null -eq $previewText -or $previewText.Current.Name -notmatch 'fps') {
        throw 'Mock preview state was not displayed'
    }
    $sliderCondition = [System.Windows.Automation.AndCondition]::new(
        [System.Windows.Automation.PropertyCondition]::new(
            [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
            [System.Windows.Automation.ControlType]::Slider),
        [System.Windows.Automation.PropertyCondition]::new(
            [System.Windows.Automation.AutomationElement]::NameProperty, '曝光 (μs)'))
    $slider = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $sliderCondition)
    if ($null -eq $slider) { throw 'Exposure slider not found' }
    $slider.GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern).SetValue(30000)
    Start-Sleep -Milliseconds 500
    $editCondition = [System.Windows.Automation.AndCondition]::new(
        [System.Windows.Automation.PropertyCondition]::new(
            [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
            [System.Windows.Automation.ControlType]::Edit),
        [System.Windows.Automation.PropertyCondition]::new(
            [System.Windows.Automation.AutomationElement]::NameProperty, '曝光 (μs) 数值'))
    $edit = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $editCondition)
    if ($null -eq $edit) { throw 'Exposure value box not found' }
    $editValue = $edit.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value
    if ($editValue -ne '30000') { throw "Exposure slider did not sync value box: $editValue" }
    Invoke-Button 'ApplyButton'
    $summaryCondition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::AutomationIdProperty, 'ParameterSummary')
    $summaryText = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $summaryCondition)
    if ($null -eq $summaryText -or $summaryText.Current.Name -notmatch '30000') {
        Write-Output "ParameterSummary after apply: $($summaryText.Current.Name)"
        throw 'Mock parameter summary did not reflect applied exposure'
    }
    $window.GetCurrentPattern([System.Windows.Automation.WindowPattern]::Pattern).Close()
    if (-not $process.WaitForExit(15000)) { throw 'WPF did not close within 15s' }
    $process.Refresh()
    Write-Output "WPF_UI_SMOKE_PASS exit=$($process.ExitCode)"
    if ($process.ExitCode -ne 0) { throw "WPF shutdown failed: $($process.ExitCode)" }
} catch {
    Write-Output "WPF_UI_SMOKE_FAIL: $($_.Exception.Message)"
    if (-not $process.HasExited) { $process.Kill() }
    exit 1
}
