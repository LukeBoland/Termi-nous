# Live test of the Cloud & VMs plugin in the running program (see live_harness.py):
#   - Puts mock aws.cmd, az.cmd and gcloud.cmd scripts in a temporary directory prepended to PATH
#   - Starts Termi-nous with cloud settings (awsProfile, gcpProject, hyperv disabled for host independence)
#   - Verifies background discovery populates profiles for AWS SSM, Azure Bastion (auto-matched), and GCP IAP
#   - Launches each discovered profile via `--profile` and verifies the exact CLI session arguments received
#   - Updates mock GCP output, runs "Look for Hyper-V VMs and Cloud Targets" from the command palette,
#     and verifies the newly discovered GCP VM becomes launchable live
#
#   python tests\live_cloud_test.py
import os
import shutil
import subprocess
import tempfile
import time

from live_harness import DEFAULT_EXE, Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane

VK_P = 0x50


def wait_file(path, seconds=8.0, step=0.15):
    end = time.time() + seconds
    while time.time() < end:
        if os.path.isfile(path) and os.path.getsize(path) > 0:
            return open(path, encoding='utf-8', errors='replace').read().strip()
        time.sleep(step)
    return ''


def write_text(path, content):
    with open(path, 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(content)


def main():
    tmp = tempfile.mkdtemp(prefix='tn_live_cloud_')
    old_path = os.environ.get('PATH', '')
    try:
        aws_log = os.path.join(tmp, 'aws_session.txt')
        az_log = os.path.join(tmp, 'az_session.txt')
        gcp_log = os.path.join(tmp, 'gcp_session.txt')
        gcp_json_path = os.path.join(tmp, 'gcp_instances.json')

        aws_list_json = os.path.join(tmp, 'aws_instances.json')
        az_vms_json = os.path.join(tmp, 'az_vms.json')
        az_bastions_json = os.path.join(tmp, 'az_bastions.json')

        write_text(aws_list_json, (
            '{"InstanceInformationList":['
            '{"InstanceId":"i-0abcdef1234567890","ComputerName":"web-prod-1","PingStatus":"Online","PlatformType":"Linux"},'
            '{"InstanceId":"i-9999999999999999","ComputerName":"offline-box","PingStatus":"ConnectionLost"}'
            ']}'
        ))
        write_text(az_vms_json, (
            '['
            '{"name":"app-vm-1","resourceGroup":"prod-rg","location":"eastus","powerState":"VM running",'
            '"id":"/subscriptions/00000000-0000-0000-0000-000000000001/resourceGroups/prod-rg/providers/Microsoft.Compute/virtualMachines/app-vm-1"},'
            '{"name":"stopped-vm","resourceGroup":"prod-rg","location":"eastus","powerState":"VM deallocated",'
            '"id":"/subscriptions/00000000-0000-0000-0000-000000000001/resourceGroups/prod-rg/providers/Microsoft.Compute/virtualMachines/stopped-vm"}'
            ']'
        ))
        write_text(az_bastions_json, '[{"name":"prod-bastion","resourceGroup":"prod-rg","location":"eastus"}]')
        write_text(gcp_json_path, (
            '['
            '{"name":"gce-api-1","zone":"https://www.googleapis.com/compute/v1/projects/demo-proj/zones/us-central1-a","status":"RUNNING"},'
            '{"name":"gce-off","zone":"us-central1-a","status":"TERMINATED"}'
            ']'
        ))

        write_text(os.path.join(tmp, 'aws.cmd'), (
            '@echo off\n'
            'if "%1"=="ssm" if "%2"=="describe-instance-information" (\n'
            '  type "' + aws_list_json + '"\n'
            '  exit /b 0\n'
            ')\n'
            'if "%1"=="ssm" if "%2"=="start-session" (\n'
            '  echo %* > "' + aws_log + '"\n'
            '  echo AWS_SSM_SESSION_OK\n'
            '  exit /b 0\n'
            ')\n'
            'exit /b 1\n'
        ))
        write_text(os.path.join(tmp, 'az.cmd'), (
            '@echo off\n'
            'if "%1"=="vm" if "%2"=="list" (\n'
            '  type "' + az_vms_json + '"\n'
            '  exit /b 0\n'
            ')\n'
            'if "%1"=="network" if "%2"=="bastion" if "%3"=="list" (\n'
            '  type "' + az_bastions_json + '"\n'
            '  exit /b 0\n'
            ')\n'
            'if "%1"=="network" if "%2"=="bastion" if "%3"=="ssh" (\n'
            '  echo %* > "' + az_log + '"\n'
            '  echo AZURE_BASTION_SESSION_OK\n'
            '  exit /b 0\n'
            ')\n'
            'exit /b 1\n'
        ))
        write_text(os.path.join(tmp, 'gcloud.cmd'), (
            '@echo off\n'
            'if "%1"=="compute" if "%2"=="instances" if "%3"=="list" (\n'
            '  type "' + gcp_json_path + '"\n'
            '  exit /b 0\n'
            ')\n'
            'if "%1"=="compute" if "%2"=="ssh" (\n'
            '  echo %* > "' + gcp_log + '"\n'
            '  echo GCP_IAP_SESSION_OK\n'
            '  exit /b 0\n'
            ')\n'
            'exit /b 1\n'
        ))

        os.environ['PATH'] = tmp + os.pathsep + old_path

        cloud_cfg = {
            'hyperv': False,
            'awsSsm': True,
            'azure': True,
            'gcp': True,
            'awsProfile': 'dev',
            'awsRegion': 'us-east-1',
            'azureUser': 'clouduser',
            'gcpProject': 'demo-proj',
        }
        with Live(tabs=[pane('Command Prompt')], start_wait=6, settings={'cloud': cloud_cfg}) as t:
            # 1. Launch discovered AWS SSM target.
            subprocess.run([DEFAULT_EXE, '--profile', 'web-prod-1 (i-0abcdef1234567890, AWS SSM)'],
                           timeout=10, check=False)
            aws_args = wait_file(aws_log, 8.0)
            t.check('ssm start-session --target i-0abcdef1234567890 --profile dev --region us-east-1' in aws_args,
                    'AWS SSM discovered profile launched with exact arguments', repr(aws_args))

            # 2. Launch discovered Azure Bastion target.
            subprocess.run([DEFAULT_EXE, '--profile', 'app-vm-1 (Azure Bastion)'],
                           timeout=10, check=False)
            az_args = wait_file(az_log, 8.0)
            t.check('network bastion ssh --name prod-bastion --resource-group prod-rg' in az_args and
                    '--auth-type ssh-key --username clouduser' in az_args,
                    'Azure Bastion discovered profile auto-matched bastion and launched', repr(az_args))

            # 3. Launch discovered GCP IAP target.
            subprocess.run([DEFAULT_EXE, '--profile', 'gce-api-1 (us-central1-a, GCP IAP)'],
                           timeout=10, check=False)
            gcp_args = wait_file(gcp_log, 8.0)
            t.check('compute ssh gce-api-1 --zone=us-central1-a --tunnel-through-iap --project=demo-proj' in gcp_args,
                    'GCP IAP discovered profile launched with --tunnel-through-iap', repr(gcp_args))

            # 4. Update mock GCP inventory, trigger live refresh from command palette, and launch the new VM.
            if os.path.exists(gcp_log):
                os.remove(gcp_log)
            write_text(gcp_json_path, (
                '['
                '{"name":"gce-api-1","zone":"us-central1-a","status":"RUNNING"},'
                '{"name":"gce-worker-2","zone":"https://www.googleapis.com/compute/v1/projects/demo-proj/zones/europe-west1-b","status":"RUNNING"}'
                ']'
            ))
            t.give_back_foreground()  # --profile brought it to the front
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Look for Hyper-V VMs and Cloud Targets')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=3.5)

            subprocess.run([DEFAULT_EXE, '--profile', 'gce-worker-2 (europe-west1-b, GCP IAP)'],
                           timeout=10, check=False)
            gcp_args2 = wait_file(gcp_log, 8.0)
            t.check('compute ssh gce-worker-2 --zone=europe-west1-b --tunnel-through-iap --project=demo-proj' in gcp_args2,
                    'command palette refresh discovered newly running GCP VM', repr(gcp_args2))

        return 1 if t.failures else 0
    finally:
        os.environ['PATH'] = old_path
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
